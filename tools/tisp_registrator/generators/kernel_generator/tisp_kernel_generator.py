#!/usr/bin/env python3
"""
TISP Kernel (Node) Generator

Taken from the SDK's tisp/tools/kernel_generator/gen_tisp_kernel.py, with these changes so the custom
operator tool can emit a node and its master JSON from one intake:
  - a buffer layout may be "any": the node runs in either layout, and every buffer must share input 0's;
  - config parameters may be caller-owned arrays (Config pointer fields);
  - code.includes holds the .cpp's includes and any file-level code before the namespace;
  - no browser UI: form/operator_form.html, served by tisp_wrapper_registration_tool.py --serve, is the UI.

kernel_spec() turns an Operator Spec (spec/model.py) into the kernel spec this generator reads (c_size_expr and
the C++ helpers it uses are here too); render() / write_rendered() produce the node files from a kernel spec.

Generates a TISP node that follows the common node API (see .claude/rules/tisp_node_design.md in the SDK):

    Node(pInputs, pOutputs, pStates, pScratch, scratchBytes, pConfig, pDefaultTunableParams,
         nodeName, nodeId, errorCtx)

taking only the arguments the node uses: pStates when it has states, pScratch / scratchBytes when it
needs scratch, pConfig / pDefaultTunableParams when it has config / runtime parameters (the master
JSON's constructor_arg_order lists the same, so tisp codegen passes exactly these).

Outputs, for a component named e.g. "gainNCh" in library "audiolib":
    includes/TISP_gainNCh.hpp
    src/AUDIOLIB/TISP_gainNCh.cpp
    TISP_gainNCh_overview.html      (human-readable summary of the generated node)

Usage:
    python3 tools/tisp_registrator/generators/kernel_generator/tisp_kernel_generator.py --spec my_kernel.json
    python3 tools/tisp_registrator/generators/kernel_generator/tisp_kernel_generator.py --spec my_kernel.json --tisp-root <sdk>/source/tisp --register --force
    python3 tools/tisp_registrator/generators/kernel_generator/tisp_kernel_generator.py --component myGain --library audiolib --description "..." \\
        --input in:"Audio input" --output out:"Audio output" --tuning "uint32_t bypassMode 0U 0 1:Bypass mode" --exec-code-file exec.txt

The spec is JSON (operator_generator.py writes one per operator, <name>_kernel_spec.json); command-line
options override it.
Imports the Operator Spec model (spec/model.py) and the standard library only.
"""

import argparse
import ast
import copy
import html
import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
from typing import Optional

from descriptors.descriptor_dtype import c_string_literal
from descriptors.descriptor_soc import SOC_CONFIGS

if not __package__:     # run as a script: put the repo root on sys.path so tools.tisp_registrator.generators.* imports (PEP 366)
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[4]))
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
    __package__ = "tools.tisp_registrator.generators.kernel_generator"
    __import__(__package__)

from spec import model as spec_model
from spec.vocabulary import library_rule
from spec.model import (
    array_count, BYPASS_PARAM, bypass_param, Code, config_templated, CustomOperator, default_icon, default_includes,
    dtype_plan, fixed_port_dtype, has_handle, is_whole_template, FLT_HALF_ULP, FLT_MAX, IDENTIFIER, input_type_name, INTEGER_RANGES,
    is_template_type, is_whole, library_generation_of, LIBRARY_INFO, MAX_BUFS, node_build_params, node_shape,
    NODE_TYPES, norm_lib_list, out_dtype_pairs, out_dtype_types, out_extra_templates, out_sizeof_type,
    op_derived, out_typed_by_kind, out_typed_port, output_only_axes, param_description, per_stream_names, STREAM_AXES,
    STRING_CPP, STRING_TYPE,
    template_inputs, tisp_names, variadic_count_name, variadic_sides, XLIBS,
)

LAYOUTS = ("interleaved", "planar", "any")  # per input / output buffer; "any": input 0's layout
KNOWN_SOCS = ("am62d", "am275")
KNOWN_DATA_TYPES = ("float", "double", "int8_t", "int16_t", "int32_t", "int64_t",
                    "uint8_t", "uint16_t", "uint32_t", "uint64_t")
IDENT = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")
UNSIGNED_TYPES = ("uint8_t", "uint16_t", "uint32_t", "uint64_t", "size_t", "unsigned")
ZERO_LITERALS = ("0", "0U", "0u", "0UL", "0ul")

# Functions of the size formulas (c_size_expr): formula name -> (C++ helper, definition).
# gen_source defines the ones a node's size expressions call, in an anonymous namespace.
SIZE_HELPERS = {
    "max": ("sizeMax", ["inline size_t sizeMax(size_t a, size_t b) { return (a > b) ? a : b; }"]),
    "min": ("sizeMin", ["inline size_t sizeMin(size_t a, size_t b) { return (a < b) ? a : b; }"]),
    "pow2_ceil": ("sizePow2Ceil", ["/* Smallest power of two >= n (1 for n <= 1), as the memory planner's pow2_ceil */",
                                   "inline size_t sizePow2Ceil(size_t n)", "{", "   size_t p = 1U;", "   while (p < n) {",
                                   "      p <<= 1U;", "   }", "   return p;", "}"]),
    # sum(<variadic input's channel / sample axis>): the axis summed over the input streams, by each one's layout
    "sum_channels": ("sizeSumChannels", ["/* Channels of the first n input streams together */", "template <typename Descs>",
                                         "inline size_t sizeSumChannels(const Descs &descs, size_t n)", "{",
                                         "   size_t total = 0U;", "   for (size_t k = 0U; k < n; k++) {",
                                         "      total += (descs[k].isInterleave == 1U) ? descs[k].width : descs[k].height;",
                                         "   }", "   return total;", "}"]),
    "sum_samples": ("sizeSumSamples", ["/* Samples of the first n input streams together */", "template <typename Descs>",
                                       "inline size_t sizeSumSamples(const Descs &descs, size_t n)", "{",
                                       "   size_t total = 0U;", "   for (size_t k = 0U; k < n; k++) {",
                                       "      total += (descs[k].isInterleave == 1U) ? descs[k].height : descs[k].width;",
                                       "   }", "   return total;", "}"]),
}


class SpecError(Exception):
    pass


def empty_spec():
    return {
        "information": {
            "component": "",
            "library": "audiolib",
            "uses": [],
            "description": "",
            "supportedSocs": list(KNOWN_SOCS),
            "dataTypes": ["float"],
        },
        "io": {"inputs": [], "outputs": [], "variadicInputs": False, "variadicOutputs": False},
        "memoryRequirements": {"states": [], "scratch": {"required": False, "description": "", "minBytes": ""}},
        "parameters": {"configuration": [], "tuning": []},
        "code": {"constructor": "", "exec": "", "includes": "", "applyParams": ""},
    }


def merge(base, over):
    for key, value in over.items():
        if isinstance(value, dict) and isinstance(base.get(key), dict):
            merge(base[key], value)
        else:
            base[key] = value
    return base


def parse_named(text, what):
    """'name:description' -> {name, description}"""
    name, _, desc = text.partition(":")
    name = name.strip()
    if not IDENT.match(name):
        raise SpecError(f"{what} '{text}': name must be a C identifier")
    return {"name": name, "description": desc.strip()}


def parse_buffer(text, what):
    """'layout:description' -> {layout, description}; layout is interleaved, planar or any"""
    layout, _, desc = text.partition(":")
    layout = layout.strip().lower()
    if layout not in LAYOUTS:
        raise SpecError(f"{what} '{text}': expected 'interleaved:', 'planar:' or 'any:description'")
    return {"layout": layout, "description": desc.strip()}


def parse_param(text, what):
    """'type name [default [min [max]]]:description' -> param dict. Use '-' to skip a field."""
    body, _, desc = text.partition(":")
    parts = body.split()
    if len(parts) < 2:
        raise SpecError(f"{what} '{text}': expected 'type name [default [min [max]]]:description'")
    fields = parts[2:] + ["-"] * (3 - len(parts[2:]))
    val = [None if f == "-" else f for f in fields[:3]]
    return {"type": parts[0], "name": parts[1], "default": val[0] or "", "min": val[1] or "", "max": val[2] or "",
            "description": desc.strip()}


def read_text(path):
    with open(path, encoding="utf-8") as fh:
        return fh.read()


def apply_cli(spec, args):
    info = spec["information"]
    for key, attr in (("component", "component"), ("library", "library"),
                      ("description", "description")):
        if getattr(args, attr) is not None:
            info[key] = getattr(args, attr)
    if args.socs:
        info["supportedSocs"] = [s.strip() for s in args.socs.split(",") if s.strip()]
    if args.uses:
        info["uses"] = [s.strip() for s in args.uses.split(",") if s.strip()]
    if args.data_types:
        info["dataTypes"] = [s.strip() for s in args.data_types.split(",") if s.strip()]
    if args.input:
        spec["io"]["inputs"] = [parse_buffer(t, "--input") for t in args.input]
    if args.output:
        spec["io"]["outputs"] = [parse_buffer(t, "--output") for t in args.output]
    if args.state:
        spec["memoryRequirements"]["states"] = [parse_named(t, "--state") for t in args.state]
    if args.scratch is not None:
        spec["memoryRequirements"]["scratch"] = {"required": True, "description": args.scratch,
                                                 "minBytes": args.scratch_min_bytes or ""}
    if args.config:
        spec["parameters"]["configuration"] = [parse_param(t, "--config") for t in args.config]
    if args.tuning:
        spec["parameters"]["tuning"] = [parse_param(t, "--tuning") for t in args.tuning]
    if args.tuning_array:
        for text in args.tuning_array:
            # 'elemType name count:description'  -> required caller-owned array
            body, _, desc = text.partition(":")
            parts = body.split(None, 2)
            if len(parts) < 3:
                raise SpecError(f"--tuning-array '{text}': expected 'elemType name countExpr:description'")
            spec["parameters"]["tuning"].append({"type": parts[0], "name": parts[1], "array": True,
                                                 "count": parts[2], "required": True, "description": desc.strip()})
    if args.ctor_code is not None:
        spec["code"]["constructor"] = args.ctor_code
    if args.ctor_code_file:
        spec["code"]["constructor"] = read_text(args.ctor_code_file)
    if args.exec_code is not None:
        spec["code"]["exec"] = args.exec_code
    if args.exec_code_file:
        spec["code"]["exec"] = read_text(args.exec_code_file)


def validate(spec):
    info = spec["information"]
    raw = info.get("component", "")
    comp, cls = tisp_names(raw)
    if not IDENT.match(comp):
        raise SpecError(f"information.component '{raw}' does not give a valid name (use letters and digits, "
                        "starting with a letter, e.g. gainNCh)")
    info["component"] = comp
    info["className"] = cls
    info["library"] = (info.get("library") or "audiolib").lower()     # as the form's default
    if info["library"] not in LIBRARY_INFO:
        raise SpecError(f"information.library must be one of: {', '.join(LIBRARY_INFO)}")
    uses = [u.lower() for u in info.get("uses") or []]
    if library_rule(info["library"], "uses_own_library") and info["library"] not in uses:
        uses.insert(0, info["library"])
    for u in uses:
        if u not in XLIBS:
            raise SpecError(f"information.uses: '{u}' must be one of: {', '.join(XLIBS)}")
    info["uses"] = [u for u in XLIBS if u in uses]
    info["supportedSocs"] = [s.lower() for s in info.get("supportedSocs") or []]
    for soc in info["supportedSocs"]:
        if soc not in KNOWN_SOCS:
            raise SpecError(f"unknown SoC '{soc}' (known: {', '.join(KNOWN_SOCS)})")
    if not info.get("dataTypes"):
        info["dataTypes"] = ["float"]
    # outDataTypes: the output's own element types (TOut), when they do not follow the input's (T)
    info["outDataTypes"] = list(info.get("outDataTypes") or [])
    for dt in info["dataTypes"] + info["outDataTypes"]:
        if dt not in KNOWN_DATA_TYPES:
            raise SpecError(f"unsupported data type '{dt}' (supported: {', '.join(KNOWN_DATA_TYPES)})")

    # dtypePairs: the (T, TOut) instantiations the node is built for, when not every T with every TOut
    pairs = [list(pr) for pr in info.get("dtypePairs") or []]
    if pairs and not info["outDataTypes"]:
        raise SpecError("information.dtypePairs needs information.outDataTypes")
    for pr in pairs:
        if len(pr) != 2 or pr[0] not in info["dataTypes"] or pr[1] not in info["outDataTypes"]:
            raise SpecError(f"information.dtypePairs: {pr} must be [T, TOut] from dataTypes and outDataTypes")
    info["dtypePairs"] = pairs
    # extraTypes: more input template parameters T1, T2, ... ({"name": "T1", "dataTypes": [...]}), each an input's own
    # element type; the node is built for every combination of them (with each (T, TOut) pair)
    extra = []
    for e in info.get("extraTypes") or []:
        if not re.fullmatch(r"T[1-9]\d*", str(e.get("name"))) or e["name"] in [x["name"] for x in extra]:
            raise SpecError(f"information.extraTypes: '{e.get('name')}' must be a distinct name T1, T2, ...")
        types = list(e.get("dataTypes") or [])
        if not types or any(dt not in KNOWN_DATA_TYPES for dt in types):
            raise SpecError(f"information.extraTypes: {e['name']} needs data types from: {', '.join(KNOWN_DATA_TYPES)}")
        extra.append({"name": e["name"], "dataTypes": types})
    info["extraTypes"] = extra
    # extraOutTypes: more output template parameters TOut1, TOut2, ... ({"name": "TOut1", "dataTypes": [...]}), each an
    # output's own element type (the number is the output's index); the class is template <T, T1.., TOut, TOut1..>
    extra_out = []
    for e in info.get("extraOutTypes") or []:
        if not re.fullmatch(r"TOut[1-9]\d*", str(e.get("name"))) or e["name"] in [x["name"] for x in extra_out]:
            raise SpecError(f"information.extraOutTypes: '{e.get('name')}' must be a distinct name TOut1, TOut2, ...")
        if not info["outDataTypes"]:
            raise SpecError("information.extraOutTypes needs information.outDataTypes (the first output type, TOut)")
        types = list(e.get("dataTypes") or [])
        if not types or any(dt not in KNOWN_DATA_TYPES for dt in types):
            raise SpecError(f"information.extraOutTypes: {e['name']} needs data types from: {', '.join(KNOWN_DATA_TYPES)}")
        extra_out.append({"name": e["name"], "dataTypes": types})
    info["extraOutTypes"] = extra_out

    io = spec["io"]
    io.pop("maxInputs", None)
    io.pop("maxOutputs", None)
    # Either side or both may be empty: a source, a sink, or a node that moves no data
    io["inputs"], io["outputs"] = io.get("inputs") or [], io.get("outputs") or []
    for key in ("inputs", "outputs"):
        if len(io[key]) > MAX_BUFS:
            raise SpecError(f"io.{key}: at most {MAX_BUFS} buffers")
        # A variadic side takes 1 to MAX_BUFS streams at construction; its one entry
        # describes every stream.
        flag = "variadic" + key.capitalize()
        io[flag] = bool(io.get(flag))
        if io[flag] and len(io[key]) != 1:
            raise SpecError(f"io.{key}: a variadic side lists one buffer, the description of every stream")
        for n, buf in enumerate(io[key]):
            buf.pop("name", None)
            buf["layout"] = str(buf.get("layout") or "").lower()
            if buf["layout"] not in LAYOUTS:
                raise SpecError(f"io.{key}[{n}]: layout must be interleaved, planar or any")
            # An output's element type: T (the input's), or TOut (outDataTypes); default TOut when there are any
            # An input is T (input0's type) unless a later input has its own fixed scalar C++ type
            if key == "inputs":
                if buf.get("type", "T") not in ["T"] + [e["name"] for e in extra] \
                        and not re.fullmatch(r"u?int(8|16|32|64)_t|float|double|bool", buf["type"]):
                    raise SpecError(f"io.inputs[{n}]: type must be T, an information.extraTypes name or a scalar C++ type")
            if key == "outputs":
                buf["type"] = buf.get("type") or ("TOut" if info["outDataTypes"] else "T")
                own = [e["name"] for e in extra_out]
                if buf["type"] in own:
                    pass
                elif buf["type"] not in ("T", "TOut") and \
                        re.fullmatch(r"u?int(8|16|32|64)_t|float|double|bool", buf["type"]):
                    pass    # an output of one fixed scalar type (not a template parameter)
                elif buf["type"] not in ("T", "TOut") or (buf["type"] == "TOut" and not info["outDataTypes"]):
                    raise SpecError(f"io.outputs[{n}]: type must be T, or TOut with information.outDataTypes"
                                    f"{' (or an information.extraOutTypes name)' if extra_out else ''}")

    mem = spec["memoryRequirements"]
    for st in mem.get("states", []):
        if not IDENT.match(st.get("name", "")):
            raise SpecError(f"memoryRequirements.states: '{st.get('name')}' is not a C identifier")
    mem.setdefault("scratch", {"required": False, "description": "", "minBytes": ""})

    names = set()
    for group in ("configuration", "tuning"):
        for p in spec["parameters"].get(group, []):
            if not IDENT.match(p.get("name", "")):
                raise SpecError(f"parameters.{group}: '{p.get('name')}' is not a C identifier")
            if (group, p["name"]) in names:
                raise SpecError(f"parameters.{group}: duplicate name '{p['name']}'")
            names.add((group, p["name"]))
            if not p.get("type"):
                raise SpecError(f"parameters.{group}.{p['name']}: missing type")
            if p.get("array"):
                if group == "tuning" and not p.get("count"):
                    raise SpecError(f"parameters.tuning.{p['name']}: array needs a 'count' expression")
                p["required"] = True  # arrays are caller-owned memory: always required
    # build: the custom library's makefile (gen_makefile), from the intake's library generation fields.
    build = spec.get("build")
    if build is not None:
        if not library_rule(info["library"], "own_makefile"):
            raise SpecError("build: a makefile is generated for the custom library only")
        for soc in build.get("thirdPartyLibs") or {}:
            if soc not in KNOWN_SOCS:
                raise SpecError(f"build.thirdPartyLibs: unknown SoC '{soc}' (known: {', '.join(KNOWN_SOCS)})")
    # Bypass: a 0/1 tuning scalar that makes exec() copy the input to the output (one buffer each side).
    bypass = spec["parameters"].get("bypass")
    if bypass:
        if not any(p["name"] == bypass and not p.get("array") for p in spec["parameters"].get("tuning", [])):
            raise SpecError(f"parameters.bypass: '{bypass}' is not a scalar tuning parameter")
        if io["variadicInputs"] or io["variadicOutputs"] or len(io["inputs"]) != 1 or len(io["outputs"]) != 1:
            raise SpecError("parameters.bypass copies the input to the output: one input and one output buffer")
    return spec


def pascal(name):
    return name[0].upper() + name[1:]


def split_ptr(ctype, name):
    """('const T *', 'pX') -> ('const T', '*pX'); ('ErrorCtxt &', 'e') -> ('ErrorCtxt', '&e')"""
    ctype = ctype.strip()
    while ctype.endswith("*") or ctype.endswith("&"):
        name = ctype[-1] + name
        ctype = ctype[:-1].rstrip()
    return ctype, name


def align_rows(rows, indent, terminator=";", comment=True):
    """rows: [(type, name, text)] -> aligned declaration lines with trailing /*!< text */."""
    split = [split_ptr(t, n) + (c,) for t, n, c in rows]
    tw = max((len(t) for t, _, _ in split), default=0)
    nw = max((len(n) + len(terminator) for _, n, _ in split), default=0)
    lines = []
    for t, n, c in split:
        decl = f"{indent}{t.ljust(tw)} {(n + terminator).ljust(nw)}"
        lines.append(f"{decl} /*!< {c} */".rstrip() if comment and c else decl.rstrip())
    return lines


def param_list(params, indent):
    """params: [(type, name)] -> aligned, comma-separated parameter lines (first line has no indent)."""
    split = [split_ptr(t, n) for t, n in params]
    tw = max(len(t) for t, _ in split)
    out = []
    for i, (t, n) in enumerate(split):
        sep = "," if i < len(split) - 1 else ")"
        out.append(("" if i == 0 else indent) + f"{t.ljust(tw)} {n}{sep}")
    return "\n".join(out)


def reindent(code, indent):
    code = (code or "").strip("\n")
    if not code.strip():
        return []
    lines = code.replace("\t", "   ").splitlines()
    pad = min((len(l) - len(l.lstrip()) for l in lines if l.strip()), default=0)
    return [(indent + l[pad:]).rstrip() if l.strip() else "" for l in lines]


def member_doc(p):
    """Doxygen text of a parameter: its description, plus its choices (0 = Off, 1 = Soft)."""
    text = p.get("description", "")
    labels = ", ".join(f"{literal_int(c['value'])} = {c['label']}" for c in p.get("choices") or [])
    return f"{text} ({labels})".strip() if labels else text


def size_cast(expr):
    """A size expression as a size_t: kept as it is when it is already one static_cast<size_t>(...)."""
    expr = str(expr).strip()
    head = "static_cast<size_t>("
    if expr.startswith(head) and expr.endswith(")"):
        depth = 0
        for i, ch in enumerate(expr[len(head) - 1:], len(head) - 1):
            depth += {"(": 1, ")": -1}.get(ch, 0)
            if depth == 0:
                if i == len(expr) - 1:
                    return expr
                break
    return f"static_cast<size_t>({expr})"


def is_unsigned(ctype):
    return any(ctype.strip().startswith(u) for u in UNSIGNED_TYPES)


def literal_int(text):
    """The whole number of a C literal such as 2U or -1."""
    return int(str(text).strip().rstrip("uUlL"))


def range_fail(expr, p):
    """C condition that is true when expr is out of the param's [min, max], or not one of its
    choices when they have gaps; '' when unbounded."""
    values = sorted(literal_int(c["value"]) for c in p.get("choices") or [])
    if values and values != list(range(values[0], values[-1] + 1)):
        return " && ".join(f"({expr} != {c['value']})" for c in
                           sorted(p["choices"], key=lambda c: literal_int(c["value"])))
    conds = []
    lo, hi = str(p.get("min") or "").strip(), str(p.get("max") or "").strip()
    if lo and not (lo in ZERO_LITERALS and is_unsigned(p["type"])):
        conds.append(f"{expr} < {lo}")
    if hi:
        conds.append(f"{expr} > {hi}")
    return conds[0] if len(conds) == 1 else " || ".join(f"({c})" for c in conds)


class Model:
    def __init__(self, spec):
        info = spec["information"]
        self.spec = spec
        self.comp = info["component"]
        self.cls = info["className"]
        self.lib = LIBRARY_INFO[info["library"]]
        self.lib_key = info["library"]
        self.ns = self.lib["ns"]
        self.desc = (info.get("description") or "").strip()
        self.socs = info["supportedSocs"]
        self.uses = info["uses"]
        self.types = info["dataTypes"]
        # A second template type TOut, the outputs' element type, when outDataTypes lists it
        self.out_types = info.get("outDataTypes") or []
        # The (T, TOut) pairs the node is instantiated for: the given ones, else every T with every TOut
        self.pairs = [tuple(pr) for pr in info.get("dtypePairs") or []] or \
            [(t, o) for t in self.types for o in self.out_types]
        # More input template parameters (T1, ...): the class is template <T, T1, ..., TOut>
        self.extra = info.get("extraTypes") or []
        # More output template parameters (TOut1, ...), after TOut
        self.extra_out = info.get("extraOutTypes") or []
        names = ["T"] + [e["name"] for e in self.extra] + (["TOut"] if self.out_types else []) \
            + [e["name"] for e in self.extra_out]
        self.tpl = ", ".join(f"typename {n}" for n in names)
        self.targs = ", ".join(names)
        combos = [()]
        for e in self.extra:
            combos = [c + (t,) for c in combos for t in e["dataTypes"]]
        out_combos = [()]
        for e in self.extra_out:
            out_combos = [c + (t,) for c in out_combos for t in e["dataTypes"]]
        self.instances = [(t, *c, *((o,) if self.out_types else ()), *oc) for t, o in
                          (self.pairs if self.out_types else [(t, None) for t in self.types]) for c in combos
                          for oc in out_combos]
        io = spec["io"]
        self.inputs, self.outputs = io["inputs"], io["outputs"]
        self.n_in, self.n_out = len(self.inputs), len(self.outputs)
        # Each output's element type; outputs of both types are checked one by one (BUF_CHECKS)
        self.out_elem = [b.get("type") or ("TOut" if self.out_types else "T") for b in self.outputs]
        self.mixed_out = len(set(self.out_elem)) > 1
        # Each input's element type; an input of its own type (not T) makes the inputs checked one by one (BUF_CHECKS)
        self.in_elem = [b.get("type") or "T" for b in self.inputs]
        self.mixed_in = any(t != "T" for t in self.in_elem)
        # A variadic side holds up to kMaxSrcAddr / kMaxDstAddr streams and counts
        # them at construction (_numInputs / _numOutputs, from numBufs), as Concat and Split do.
        self.var_in, self.var_out = bool(io.get("variadicInputs")), bool(io.get("variadicOutputs"))
        self.inplace = bool(io.get("inplace"))     # the output descriptor must describe the input's memory
        # A side without buffers (a source has no inputs, a sink no outputs) has no members, accessors or address binding
        self.has_in = self.n_in > 0 or self.var_in
        self.has_out = self.n_out > 0 or self.var_out
        self.multi_in = self.n_in > 1 or self.var_in
        self.multi_out = self.n_out > 1 or self.var_out
        self.cap_in = "kMaxSrcAddr" if self.var_in else f"{self.n_in}U"
        self.cap_out = "kMaxDstAddr" if self.var_out else f"{self.n_out}U"
        self.count_in = "_numInputs" if self.var_in else f"{self.n_in}U"
        self.count_out = "_numOutputs" if self.var_out else f"{self.n_out}U"
        mem = spec["memoryRequirements"]
        self.states = mem.get("states", [])
        # States reset clears (history); a state the kernel computes (balanceFader's gains) keeps its values
        self.cleared_states = [st for st in self.states if st.get("clearOnReset", True)]
        self.scratch = mem.get("scratch", {})
        self.scratch_req = bool(self.scratch.get("required"))
        self.config = spec["parameters"].get("configuration", [])
        self.tuning = spec["parameters"].get("tuning", [])
        self.ctor_code = spec["code"].get("constructor", "")
        self.exec_code = spec["code"].get("exec", "")
        # The library's set call (body of applyTunableParams): setParams stages a copy, checks it and hands it here
        self.apply_code = spec["code"].get("applyParams", "")
        self.includes = spec["code"].get("includes") or ""     # empty: default_includes
        self.build_t = f"{self.cls}Config"
        # A Config field typed by a template parameter (or the master JSON's config_templated) makes the struct a template,
        # as TunableParams: over T alone when only T is used (the SDK's GainOffsetConfig<T>, TVM codegen's Config<T>), else
        # over the class's full list (Config<T, T1, TOut>, the order of the class's template parameters)
        cfg_words = {w for p in self.config for w in re.findall(r"\w+", str(p.get("type", "")))}
        self.cfg_tpl = bool(info.get("configTemplated")) or bool(cfg_words & set(names))
        self.cfg_full = bool(cfg_words & (set(names) - {"T"}))
        self.cfg_decl = self.tpl if self.cfg_full else "typename T"
        self.cfg_args = self.targs if self.cfg_full else "T"
        self.build_ref = f"{self.build_t}<{self.cfg_args}>" if self.cfg_tpl else self.build_t
        self.tune_t = f"{self.cls}TunableParams"
        # A tunable field typed by a template parameter other than T (T1, TOut, ...): the struct takes the class's full list
        used = {w for p in self.tuning for w in re.findall(r"\w+", str(p.get("type", "")))}
        self.tune_full = bool(used & (set(names) - {"T"}))
        self.tune_tpl = self.tpl if self.tune_full else "typename T"
        self.tune_args = self.targs if self.tune_full else "T"
        self.id_t = f"{self.cls}ParamId"
        self.required_tuning = [p for p in self.tuning if p.get("required")]
        self.config_arrays = [p for p in self.config if p.get("array")]
        # kernel_spec() gives the operator's has_handle; a kernel spec without the entry has one when it uses a library
        self.has_handle = bool(mem.get("handle", {"required": self.uses})["required"])
        self.bypass = spec["parameters"].get("bypass")
        self.build = spec.get("build")
        # Staged when the code has runtime parameters to apply: bypass alone stays in the node
        self.staged = any(p["name"] != self.bypass for p in self.tuning) and bool(self.apply_code.strip())

    def tmember(self, p):
        """Name of a tunable member inside the TunableParams struct: the parameter's name, the field tisp
        sets from the master JSON parameter_name (pCoeffs, an array's pointer)."""
        return p["name"]

    def tmember_type(self, p):
        return f"{p['type']} *" if p.get("array") else p["type"]

    def in_ref(self, i="0"):
        return f"_in[{i}]" if self.multi_in else "_in"

    def out_ref(self, i="0"):
        return f"_out[{i}]" if self.multi_out else "_out"

    def anchor_ref(self):
        """The descriptor naming the node's geometry and the layout "any" buffers follow: input 0, else output 0."""
        return self.in_ref() if self.has_in else self.out_ref()


def tune_tparams(m):
    """@tparam doc lines of the tunable struct."""
    if not m.tune_full:
        return [" * @tparam T : Node element type."]
    return [f" * @tparam {n.strip()} : Node template type, as in {m.cls}." for n in m.targs.split(",")]


LICENSE = """// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL
"""


def ctor_params(m):
    """The constructor's (type, name) arguments: only those the node uses, then its name and ID."""
    params = [("const TISP_BufDescList *", "pInputs"), ("const TISP_BufDescList *", "pOutputs")]
    if m.states:
        params.append(("const TISP_BufDescList *", "pStates"))
    if m.scratch_req:
        params += [("void *", "pScratch"), ("size_t", "scratchBytes")]
    if m.config:
        params.append((f"const {m.build_ref} *", "pConfig"))
    if m.tuning:
        params.append((f"const {m.tune_t}<{m.tune_args}> *", "pDefaultTunableParams"))
    return params + [("const char *", "nodeName"), ("uint32_t", "nodeId"), ("ErrorCtxt &", "errorCtx")]


def layout_list(bufs):
    return ", ".join(f"[{i}] {b['layout']}" for i, b in enumerate(bufs))


def buf_count_text(n):
    return f"exactly {n} buffer{'s' if n > 1 else ''}"


def io_doc(bufs, variadic, cap):
    """The pInputs / pOutputs constructor doc: the buffer count and each buffer's layout."""
    if not bufs:
        return "none, the node has no buffers on this side (`nullptr` or an empty group)"
    if variadic:
        return f"1 to @ref {cap} buffers, one per stream, each {bufs[0]['layout']}"
    return f"{buf_count_text(len(bufs))}: {layout_list(bufs)}"


def gen_header(m):
    L = [LICENSE, "#pragma once", "", '#include "TISP_common.hpp"', '#include "TISP_ErrorCtxt.hpp"']
    if m.multi_in or m.multi_out:
        L.append("#include <array>")
    L += ["", "namespace TISP {", "", f"namespace {m.ns} {{", "", "/**", f" *  @ingroup {m.lib['group']}", " */", "",
          "/**@{*/", ""]

    # Param IDs
    if m.tuning:
        L += ["/**", f" * @brief Runtime parameter IDs of the @ref {m.cls} node for setParams / getParams.", " */",
              f"enum class {m.id_t} : uint16_t {{"]
        ids = [(f"k{pascal(p['name'])}", member_doc(p) or p["name"]) for p in m.tuning]
        ids.append(("kAll", f"all tunable params as one @ref {m.tune_t} payload"))
        w = max(len(n) for n, _ in ids)
        for i, (n, d) in enumerate(ids):
            sep = "," if i < len(ids) - 1 else " "
            L.append(f"   {n.ljust(w)} = {i}{sep} /**< {n}: {d} */")
        L += ["};", ""]

    # Build params: none without config parameters, as the SDK nodes leave out an empty struct
    if m.config:
        L += ["/**", f" * @brief Construction-time (non-tunable) parameters of the @ref {m.cls} node.", " *",
              " * @details Fixed for the node's lifetime; " + ("required." if m.config_arrays
                                                           else "`nullptr` selects the defaults.")]
        if m.cfg_tpl:
            L += [" *"] + ([f" * @tparam {n.strip()} : Node template type, as in {m.cls}." for n in m.targs.split(",")]
                           if m.cfg_full else [" * @tparam T : Node element type."])
        L += [" */", f"template <{m.cfg_decl}> struct {m.build_t} {{" if m.cfg_tpl else f"struct {m.build_t} {{"]
        L += align_rows([(m.tmember_type(p), f"{m.tmember(p)} = nullptr",
                          f"{p.get('description', '')} (caller-owned array; required)".strip())
                         if p.get("array") else
                         (p["type"], f"{p['name']} = {p['default']}" if p.get("default") else p["name"],
                          member_doc(p)) for p in m.config], "   ")
        L += ["};", ""]

    # Tunable params
    L += ["/**", f" * @brief Tunable parameters of the @ref {m.cls} node, with their default values.", " *"]
    if m.tuning:
        req = "required" if m.required_tuning else "`nullptr` selects the defaults"
        L += [f" * @details Initial runtime parameters and the @ref {m.id_t}::kAll payload; {req}.",
              " *", *tune_tparams(m), " */", f"template <{m.tune_tpl}> struct {m.tune_t} {{"]
        rows = []
        for p in m.tuning:
            if p.get("array"):
                rows.append((m.tmember_type(p), f"{m.tmember(p)} = nullptr",
                             f"{p.get('description', '')} (caller-owned array)".strip()))
            else:
                rows.append((p["type"], f"{p['name']} = {p['default']}" if p.get("default") else p["name"],
                             member_doc(p)))
        L += align_rows(rows, "   ")
        L += ["};", ""]
    else:
        L += [f" * @details {m.cls} has no tunable parameters; its constructor takes none.", " *", *tune_tparams(m),
              " */", f"template <{m.tune_tpl}> struct {m.tune_t} {{}};", ""]

    # Class doc
    brief = f"Provides node-level APIs for the {m.cls} node."
    libs = ", ".join(LIBRARY_INFO[u]["prefix"] for u in m.uses) if m.uses else "none (custom kernel)"
    socs = ", ".join(s.upper() for s in m.socs) if m.socs else "none listed"
    L += ["/**", f" * \\class {m.cls}", f" * @brief {brief}", f" * @tparam T : Supports {', '.join(m.types)}."]
    L += [f" * @tparam {e['name']} : Element type of its own input(s); supports {', '.join(e['dataTypes'])}."
          for e in m.extra]
    if m.out_types:
        L.append(f" * @tparam TOut : Output element type; supports {', '.join(m.out_types)}.")
    L += [f" * @tparam {e['name']} : Element type of its own output(s); supports {', '.join(e['dataTypes'])}."
          for e in m.extra_out]
    L.append(" *")
    details = m.desc or f"{m.cls} node."
    L.append(f" * @details {details}")
    L += [" *", f" * @par Libraries: {libs}", f" * @par Supported SoCs: {socs}", " */", ""]

    # Members
    L.append(f"template <{m.tpl}> class {m.cls} final : public VirtualOp {{")
    L.append("")
    rows = [("NodeInfo", "_nodeInfo", "Node name, parameters, buffer params, and ID")]
    if m.multi_in:
        rows += [(f"std::array<TISP_BufDesc2D, {m.cap_in}>", "_in", "Input buffer descriptors"),
                 (f"std::array<void *, {m.cap_in}>", "_inputs", "Input buffer pointers; @ref setAddr rebinds them")]
    elif m.has_in:
        rows.append(("TISP_BufDesc2D", "_in", "Input buffer descriptor; @ref setAddr rebinds its pBuf"))
    if m.var_in:
        rows.append(("size_t", "_numInputs", "Number of input streams (pInputs->numBufs)"))
    if m.multi_out:
        rows += [(f"std::array<TISP_BufDesc2D, {m.cap_out}>", "_out", "Output buffer descriptors"),
                 (f"std::array<void *, {m.cap_out}>", "_outputs", "Output buffer pointers; @ref setAddr rebinds them")]
    elif m.has_out:
        rows.append(("TISP_BufDesc2D", "_out", "Output buffer descriptor; @ref setAddr rebinds its pBuf"))
    if m.var_out:
        rows.append(("size_t", "_numOutputs", "Number of output streams (pOutputs->numBufs)"))
    for st in m.states:
        rows.append(("TISP_BufDesc2D", f"_{st['name']}", st.get("description") or f"{st['name']} state buffer"))
    if m.scratch_req:
        rows += [("void *", "_scratch", m.scratch.get("description") or "Scratch buffer"),
                 ("size_t", "_scratchBytes", "Size of the scratch buffer in bytes")]
    if m.config:
        rows.append((m.build_ref, "_config", "Construction-time parameters"))
    if m.tuning:
        rows.append((f"{m.tune_t}<{m.tune_args}>", "_tunableParams", "Current tunable parameters"))
        rows += [("size_t", rows_member(p), f"Rows of {p['name']}: its {p['rows']['axis']} axis, taken from the data last set")
                 for p in m.tuning if p.get("rows")]
    L += align_rows(rows, "   ")
    if m.has_handle:
        L += ["", "   TISP::HandlePtr<char> _handle; /*!< Handle to the low level kernel called in exec() */"]
    if m.bypass:
        L += ["", "   /**",
              "    * @brief Copies the input buffer described by @ref _in to the output buffer described by @ref _out,",
              "    *        row by row, honouring both row pitches.",
              "    *",
              "    * @retval None",
              "    * @throw None",
              "    */",
              "   void bypassCopy() noexcept;"]
    if m.staged:
        tt = f"{m.tune_t}<{m.tune_args}>"
        L += ["", "   /**", "    * @brief Checks every tunable parameter of @p params against its range.", "    *",
              "    * @param [in] params   : Tunable parameters to check",
              "    * @param [in] funcName : Function name for the error report",
              "    * @param [in] errorCtx : Error context for reporting an out-of-range parameter",
              "    * @retval true  : Every parameter is in range.", "    * @retval false : A parameter is out of range.",
              "    */",
              f"   bool checkTunableParams(const {tt} &params, const char *funcName, ErrorCtxt &errorCtx) noexcept;",
              "", "   /**", "    * @brief Hands checked tunable parameters to the kernel's set function, then keeps them.", "    *",
              "    * @param [in] params   : Tunable parameters to apply",
              "    * @param [in] errorCtx : Error context for reporting a kernel error", "    */",
              f"   void applyTunableParams(const {tt} &params, ErrorCtxt &errorCtx) noexcept;"]
    L += ["", " public:"]

    # Constructors
    ctor_doc = [
        "   /**",
        f"    * @brief Creates {'an' if m.cls[0] in 'AEIOU' else 'a'} {m.cls} node.",
        "    *",
        "    * @details Validates the buffer descriptors and parameters, then initializes the node.",
        "    *",
    ]
    pdoc = [
        ("pInputs", f"Input buffer descriptors; {io_doc(m.inputs, m.var_in, m.cap_in)}."),
        ("pOutputs", f"Output buffer descriptors; {io_doc(m.outputs, m.var_out, m.cap_out)}."),
        ("pStates", f"State buffer descriptors; exactly {len(m.states)}: " + ", ".join(s["name"] for s in m.states) + "."),
        ("pScratch", (m.scratch.get("description") or "Scratch buffer") + "; required."),
        ("scratchBytes", "Size of @c pScratch in bytes."),
        ("pConfig", "Construction-time parameters; required." if m.config_arrays else
         "Construction-time parameters, or `nullptr` for the defaults."),
        ("pDefaultTunableParams", "Initial tunable parameters; required." if m.required_tuning
         else "Initial tunable parameters, or `nullptr` for the defaults."),
        ("nodeName", "Name of the node"),
        ("nodeId", "ID of the node"),
        ("errorCtx", "Error context for reporting constructor errors"),
    ]
    taken = {n for _, n in ctor_params(m)}
    pdoc = [(n, d) for n, d in pdoc if n in taken]
    w = max(len(n) for n, _ in pdoc)
    ctor_doc += [f"    * @param [in] {n.ljust(w)} : {d}" for n, d in pdoc]
    ctor_doc += ["    *", "    * @throw None", "    */"]
    L += ctor_doc
    L.append(f"   {m.cls}({param_list(ctor_params(m), ' ' * (4 + len(m.cls)))};")

    # VirtualOp overrides
    in_map = ("0 to _numInputs-1: input buffers" if m.var_in else
              f"0 to {m.n_in - 1}: input buffers" if m.multi_in else "0: input buffer")
    out_map = ("0 to _numOutputs-1: output buffers" if m.var_out else
               f"0 to {m.n_out - 1}: output buffers" if m.multi_out else "0: output buffer")
    in_addr = ["",
          "   /**", "    * @brief Get the address of an input buffer", "    *", "    * Buffer Address Mapping:",
          f"    * - index {in_map} - managed by setAddr()", "    *",
          "    * @param[in]  index : Index of the input buffer",
          "    * @retval     void* : Pointer to the input buffer, or nullptr if the index is invalid", "    */",
          "   void *getInputAddr(size_t index) const noexcept override;"]
    out_addr = ["",
          "   /**", "    * @brief Get the address of an output buffer", "    *", "    * Buffer Address Mapping:",
          f"    * - index {out_map} - managed by setAddr()", "    *",
          "    * @param[in]  index : Index of the output buffer",
          "    * @retval     void* : Pointer to the output buffer, or nullptr if the index is invalid", "    */",
          "   void *getOutputAddr(size_t index) const noexcept override;"]
    in_num = ["",
          "   /**", "    * @brief Get the number of input buffers", "    *",
          "    * @retval    size_t : The number of input buffers", "    */",
          "   size_t getNumInputs() const noexcept override;"]
    out_num = ["",
          "   /**", "    * @brief Get the number of output buffers", "    *",
          "    * @retval    size_t : The number of output buffers", "    */",
          "   size_t getNumOutputs() const noexcept override;"]
    # A side without buffers keeps the VirtualOp defaults (no buffers), as a source node such as whiteNoise does
    L += ((in_addr if m.has_in else []) + (out_addr if m.has_out else []) +
          (in_num if m.has_in else []) + (out_num if m.has_out else []) +
          ["",
          "   /**", "    * @brief Set source and destination addresses for the operation", "    *",
          "    * @param [in] addrs  : Structure containing source and destination addresses",
          "    * @param [in] mode   : Mode of address setting (input, output, or both)", "    */",
          "   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;", ""])
    if m.tuning:
        L += ["   /**", "    * @brief Update runtime parameters with detailed error reporting", "    *",
              "    * @param [in] paramId      : Parameter ID to update (@ref " + m.id_t + ")",
              "    * @param [in] value        : Pointer to a buffer containing the new parameter value",
              "    * @param [in] size         : The size in bytes of the payload",
              "    * @param [in,out] errorCtx : Error context for reporting errors", "    *",
              "    * @retval true         : Parameters updated successfully",
              "    * @retval false        : Failed to update parameters", "    */",
              "   bool setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept override;",
              "",
              "   /**", "    * @brief Retrieve current runtime parameters with detailed error reporting", "    *",
              "    * @param [in] paramId      : Parameter ID to query (@ref " + m.id_t + ")",
              "    * @param [out] value       : Pointer to a buffer where parameters will be stored",
              "    * @param [in,out] size     : Input: capacity of value in bytes. Output: bytes written or required.",
              "    * @param [in,out] errorCtx : Error context for reporting errors", "    *",
              "    * @retval true          : Parameters retrieved successfully",
              "    * @retval false         : Failed to retrieve parameters", "    */",
              "   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;",
              ""]
    L += ["   /**", "    * @brief Execute the operation", "    */", "   void exec() noexcept override;", ""]
    if m.cleared_states:
        L += ["   /**", "    * @brief Clear the state buffers, so processing restarts from a cold start", "    */",
              "   void cleanInternalBuffers() noexcept override;", ""]
    L += [
          "   /**", "    * @brief Get the name of the node", "    *", "    * @retval const char* The name of the node",
          "    */",
          "   const char *getNodeName() const noexcept override { return _nodeInfo.getNodeName(); }", "",
          "   /**", "    * @brief Get the ID of the node", "    *", "    * @retval uint32_t The ID of the node", "    */",
          "   uint32_t getNodeId() const noexcept override { return _nodeInfo.getNodeId(); }", "",
          "   /**", "    * @brief Get the parameters of the node", "    *",
          "    * @retval const char* The parameters of the node", "    */",
          "   const char *getNodeParams() const noexcept override { return _nodeInfo.getNodeParams(); }", "",
          "   /**", "    * @brief Get the input and output buffer parameters of the node", "    *",
          "    * @retval const NodeBufParams& : The node's i/o buffer properties", "    */",
          "   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }",
          "", "   /**", "    * @brief Destructor", "    */", f"   ~{m.cls}() = default;", "};", "", "/** @} */", "",
          f"}} // namespace {m.ns}", "", "} // namespace TISP", ""]
    return "\n".join(L)


def gen_ctor_body(m):
    B = []
    where = f'"{m.cls} constructor"'
    if m.config and not m.config_arrays:
        B += [f"   _config = (pConfig != nullptr) ? *pConfig : {m.build_ref}{{}};", ""]

    # Null checks for required pointers (scratch, build and default params and their arrays)
    chain = []
    if m.config_arrays:
        chain.append(("pConfig == nullptr",
                      f'errorCtx.setNullPointerError({where}, "build params pointer pConfig is null");'))
        for p in m.config_arrays:
            mem = m.tmember(p)
            chain.append((f"pConfig->{mem} == nullptr",
                          f'errorCtx.setNullPointerError({where}, "pointer pConfig->{mem} is null");'))
    if m.scratch_req:
        chain.append(("pScratch == nullptr", f'errorCtx.setNullPointerError({where}, "scratch pointer pScratch is null");'))
    if m.required_tuning:
        chain.append(("pDefaultTunableParams == nullptr",
                      f'errorCtx.setNullPointerError({where}, "default params pointer pDefaultTunableParams is null");'))
        for p in m.required_tuning:
            if p.get("array"):
                mem = m.tmember(p)
                chain.append((f"pDefaultTunableParams->{mem} == nullptr",
                              f'errorCtx.setNullPointerError({where}, "pointer pDefaultTunableParams->{mem} is null");'))
    if chain:
        for i, (cond, act) in enumerate(chain):
            B.append(f"   {'if' if i == 0 else 'else if'} ({cond}) {{")
            B += [f"      {act}", "   }"]
        B.append("   else {")
        if m.config_arrays:
            B.append("      _config = *pConfig;")
        if m.required_tuning:
            B.append("      _tunableParams = *pDefaultTunableParams;")
        if not (m.config_arrays or m.required_tuning):
            B.append("      /* Nothing to do here */")
        B += ["   }", ""]
    if m.tuning and not m.required_tuning:
        B += [f"   _tunableParams = (pDefaultTunableParams != nullptr) ? *pDefaultTunableParams : {m.tune_t}<{m.tune_args}>{{}};", ""]

    # Buffer-list checks and descriptor binding
    n_st = len(m.states)
    lo_in, hi_in = ("1U", f"static_cast<size_t>({m.cap_in})") if m.var_in else (f"{m.n_in}U", f"{m.n_in}U")
    lo_out, hi_out = ("1U", f"static_cast<size_t>({m.cap_out})") if m.var_out else (f"{m.n_out}U", f"{m.n_out}U")
    what = f"\"{m.cls} constructor (outputs)\""
    what_in = f"\"{m.cls} constructor (inputs)\""
    if m.mixed_in:      # an input of its own element type: the count, then each buffer as its own type
        lists = [f"TISP_checkBufCount(pInputs, {m.n_in}U, {what_in}, errorCtx)"]
        lists += [f"TISP_checkBufAt<{t}>(pInputs, {i}U, {what_in}, errorCtx)" for i, t in enumerate(m.in_elem)]
    else:
        lists = [f"TISP_checkBufDescList<T>(pInputs, {lo_in}, {hi_in}, {what_in}, errorCtx)"]
    if m.mixed_out:     # outputs of both element types: the count, then each buffer as its own type
        lists += [f"TISP_checkBufCount(pOutputs, {m.n_out}U, {what}, errorCtx)"]
        lists += [f"TISP_checkBufAt<{t}>(pOutputs, {i}U, {what}, errorCtx)" for i, t in enumerate(m.out_elem)]
    else:
        lists += [f"TISP_checkBufDescList<{m.out_elem[0] if m.out_elem else 'T'}>(pOutputs, {lo_out}, {hi_out}, {what}, errorCtx)"]
    if m.states:
        lists.append(f"TISP_checkBufDescList<T>(pStates, {n_st}U, {n_st}U, \"{m.cls} constructor (states)\", errorCtx)")
    B += [f"{'   if (' if i == 0 else '       '}{c}{' &&' if i < len(lists) - 1 else ') {'}" for i, c in enumerate(lists)]
    if m.var_in:
        B.append("      _numInputs = pInputs->numBufs;")
    if m.var_out:
        B.append("      _numOutputs = pOutputs->numBufs;")
    if m.multi_in:
        B += [f"      for (size_t i = 0U; i < {m.count_in}; i++) {{",
              "         _in[i]     = pInputs->pDesc[i]; // NOLINT(MISRA.PTR.ARITH)", "         _inputs[i] = _in[i].pBuf;",
              "      }"]
    elif m.has_in:
        B.append("      _in = pInputs->pDesc[0];")
    if m.multi_out:
        B += [f"      for (size_t i = 0U; i < {m.count_out}; i++) {{",
              "         _out[i]     = pOutputs->pDesc[i]; // NOLINT(MISRA.PTR.ARITH)",
              "         _outputs[i] = _out[i].pBuf;", "      }"]
    elif m.has_out:
        B.append("      _out = pOutputs->pDesc[0];")
    if m.inplace:
        B += ["      if ((_in.pBuf != _out.pBuf) || (_in.width != _out.width) || (_in.height != _out.height) ||",
              "          (_in.pitchBytes != _out.pitchBytes) || (_in.isInterleave != _out.isInterleave)) {",
              f"         errorCtx.setInvalidParameterError({where}, \"output must describe the same memory as the input (in place)\");",
              "      }"]
    for k, st in enumerate(m.states):
        B.append(f"      _{st['name']} = pStates->pDesc[{k}];" + (" // NOLINT(MISRA.PTR.ARITH)" if k > 0 else ""))
    if m.scratch_req:
        B += ["      _scratch      = pScratch;", "      _scratchBytes = scratchBytes;"]

    # Layout checks: one per buffer, or one loop over a variadic side's streams
    loops = []
    checks = []
    for kind, bufs, ref, variadic, count in (("input", m.inputs, m.in_ref, m.var_in, m.count_in),
                                             ("output", m.outputs, m.out_ref, m.var_out, m.count_out)):
        if not variadic:
            continue
        b = bufs[0]
        if b["layout"] == "any":
            # Either layout, as long as every stream shares input 0's
            first = 1 if (kind == "input" or not m.has_in) else 0
            cond = f"{ref('i')}.isInterleave != {m.anchor_ref()}.isInterleave"
            msg = f"every {kind} stream must match {'input' if m.has_in else 'output'} 0's layout"
        else:
            first = 0
            want = "1U" if b["layout"] == "interleaved" else "0U"
            cond, msg = f"{ref('i')}.isInterleave != {want}", f"every {kind} stream must be {b['layout']}"
        loops += [f"      for (size_t i = {first}U; (i < {count}) && errorCtx.isSuccess(); i++) {{",
                  f"         if ({cond}) {{", f'            errorCtx.setInvalidParameterError({where}, "{msg}");',
                  "         }", "      }"]
    for kind, bufs, ref, multi, variadic in (("input", m.inputs, m.in_ref, m.multi_in, m.var_in),
                                             ("output", m.outputs, m.out_ref, m.multi_out, m.var_out)):
        if variadic:
            continue
        for i, b in enumerate(bufs):
            buf = ref(str(i)) if multi else ref()
            if b["layout"] == "any":
                # Either layout, as long as every buffer shares input 0's
                if i == 0 and (kind == "input" or not m.has_in):
                    continue
                checks.append((f"{buf}.isInterleave != {m.anchor_ref()}.isInterleave",
                               f"{kind} {i} layout must match {'input' if m.has_in else 'output'} 0"))
                continue
            want = "1U" if b["layout"] == "interleaved" else "0U"
            checks.append((f"{buf}.isInterleave != {want}", f"{kind} {i} must be {b['layout']}"))

    # Value checks
    for p in m.config:
        if p.get("array"):
            continue
        cond = range_fail(f"_config.{p['name']}", p)
        if cond:
            checks.append((cond, f"{p['name']} is out of range"))
    for p in m.tuning:
        if not p.get("array") and not m.staged:
            cond = range_fail(f"_tunableParams.{p['name']}", p)
            if cond:
                checks.append((cond, f"{p['name']} is out of range"))
    if m.scratch_req and str(m.scratch.get("minBytes") or "").strip():
        checks.append((f"_scratchBytes < {size_cast(m.scratch['minBytes'])}", "scratch buffer is too small"))
    if loops:
        B.append("")
        B += loops
    # A staged node checks its default tunable parameters in one call, as setParams checks a new set
    last = f"(void) checkTunableParams(_tunableParams, {where}, errorCtx);" if m.staged else "/* Nothing to do here */"
    if checks or m.staged:
        ind = "         " if loops else "      "
        B.append("")
        if loops:
            B.append("      if (errorCtx.isSuccess()) {")
        for i, (cond, msg) in enumerate(checks):
            B.append(f"{ind}{'if' if i == 0 else 'else if'} ({cond}) {{")
            B += [f'{ind}   errorCtx.setInvalidParameterError({where}, "{msg}");', f"{ind}}}"]
        B += [f"{ind}else {{", f"{ind}   {last}", f"{ind}}}"] if checks else [f"{ind}{last}"]
        if loops:
            B.append("      }")
    B += ["   }", ""]

    # Initialization gated on success
    in0 = m.anchor_ref()
    pin = "pInputs" if m.has_in else "nullptr"
    pout = "pOutputs" if m.has_out else "nullptr"
    B += ["   if (errorCtx.isSuccess()) {",
          "      // Initialize _params and bufParams with the node parameters"]
    if m.has_in or m.has_out:       # a node without ports has no geometry to report
        B += ["      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "
              f"\"width=%zu,height=%zu,isInterleave=%u\", {in0}.width,",
              f"                      {in0}.height, static_cast<uint32_t>({in0}.isInterleave));"]
    B.append(f"      TISP_setNodeBufParams(&_nodeInfo.bufParams, {pin}, {pout});")
    user = reindent(m.ctor_code, "      ")
    if user:
        B.append("")
        B += user
    if m.staged:
        B += ["", "      if (errorCtx.isSuccess()) {", "         applyTunableParams(_tunableParams, errorCtx);", "      }"]
    B.append("   }")
    return B


def zero_state(st):
    """Lines that zero one state buffer row by row (rows may be padded)."""
    n = f"_{st['name']}"
    return [f"for (size_t row = 0U; row < {n}.height; row++) {{",
            f"   (void) memset(static_cast<char *>({n}.pBuf) + (row * {n}.pitchBytes), 0, {n}.width * sizeof(T));", "}"]


def leave_bypass(m, new_value, indent):
    """Lines that zero every state when bypass is switched off: the states are stale, so
    processing resumes from a cold start (as the SDK's cascadeBiquad does)."""
    if not (m.bypass and m.cleared_states):
        return []
    L = [f"if ((_tunableParams.{m.bypass} != 0U) && ({new_value} == 0U)) {{",
         "   // Leaving bypass: the states are stale, so resume from a cold start"]
    for st in m.cleared_states:
        L += ["   " + x for x in zero_state(st)]
    L.append("}")
    return [indent + x for x in L]


def gen_clean_states(m):
    """cleanInternalBuffers(): zeroes every state, so a reset chain restarts from a cold start (as the SDK's fir)."""
    L = [f"template <{m.tpl}> void {m.cls}<{m.targs}>::cleanInternalBuffers() noexcept", "{"]
    for st in m.cleared_states:
        L += [f"   if (_{st['name']}.pBuf != nullptr) {{"] + ["      " + x for x in zero_state(st)] + ["   }"]
    return L + ["}", ""]


def count_bytes(p):
    """Byte size of a tunable array: its element count times its element size."""
    count = str(p["count"]).strip()
    if not (re.fullmatch(r"\d+[uU]?", count) or size_cast(count) == count):
        count = f"({count})"
    if p.get("rows"):       # count is one row's elements: the rows are the stored ones
        return f"{count} * {rows_member(p)} * sizeof({p['type']})"
    return f"{count} * sizeof({p['type']})"


def rows_member(p):
    """The node member holding the rows of an array whose own axis comes from the incoming data."""
    return f"_{p['name']}Rows"


def set_rows_lines(p, where, kid, indent, copy):
    """setParams case body of an array with an own-size axis (spec 'rows'): size is a non-zero multiple of a row,
    its rows one of the axis's allowed values (any when the operator lists none); copy: the lines storing the array."""
    r, mem = p["rows"], rows_member(p)
    count = str(p["count"]).strip()
    if not (re.fullmatch(r"\d+[uU]?", count) or size_cast(count) == count):
        count = f"({count})"
    L = [f"size_t rowBytes = {count} * sizeof({p['type']});",
         f"if ((size == 0U) || (rowBytes == 0U) || ((size % rowBytes) != 0U)) {{",
         f'   errorCtx.setInvalidParameterError({where}, "Value size is not a multiple of one {r["axis"]} row for {kid}");',
         "}"]
    rows = "(size / rowBytes)"
    if r.get("allowed"):
        L += [f"else if (!({' || '.join(f'({rows} == {a})' for a in r['allowed'])})) {{",
              f'   errorCtx.setInvalidParameterError({where}, "{r["axis"]} is not an allowed value for {kid}");', "}"]
    L += ["else {"] + ["   " + x for x in copy] + [f"   {mem} = {rows};", "}"]
    return [indent + x for x in L]


def gen_check_apply(m):
    """checkTunableParams() and applyTunableParams() of a staged node (as the SDK's balanceFader): one range check
    for a whole set, and the kernel's set call (code.applyParams), keeping the set only when the kernel took it."""
    tt = f"{m.tune_t}<{m.tune_args}>"
    conds = []
    for p in m.tuning:
        if p.get("array"):
            mem = m.tmember(p)
            conds.append((f"params.{mem} == nullptr", "setNullPointerError", f"pointer {mem} is null"))
        else:
            cond = range_fail(f"params.{p['name']}", p)
            if cond:
                conds.append((cond, "setInvalidParameterError", f"{p['name']} is out of range"))
    L = [f"template <{m.tpl}>",
         f"bool {m.cls}<{m.targs}>::checkTunableParams(const {tt} &params, const char *funcName, ErrorCtxt &errorCtx) noexcept",
         "{"]
    for i, (cond, call, msg) in enumerate(conds):
        L += [f"   {'if' if i == 0 else 'else if'} ({cond}) {{", f'      errorCtx.{call}(funcName, "{msg}");', "   }"]
    L += ["   else {", "      /* Nothing to do here */", "   }"] if conds else ["   (void) params;", "   (void) funcName;"]
    L += ["", "   return errorCtx.isSuccess();", "}", "",
          f"template <{m.tpl}>",
          f"void {m.cls}<{m.targs}>::applyTunableParams(const {tt} &params, ErrorCtxt &errorCtx) noexcept", "{"]
    L += reindent(m.apply_code, "   ")
    L += ["", "   if (errorCtx.isSuccess()) {", "      _tunableParams = params;", "   }", "}", ""]
    return L


def staged_set_body(m):
    """setParams() of a staged node: each case fills a copy of the tunable parameters (an array is written in place,
    as the SDK nodes do), the copy is checked whole, then bypass stays in the node and the rest goes to the kernel."""
    idt, tt, where = m.id_t, f"{m.tune_t}<{m.tune_args}>", f'"{m.cls}::setParams"'
    S = [f"   {tt} params = _tunableParams;", "",
         "   if (value == nullptr) {", f'      errorCtx.setNullPointerError({where}, "value pointer is null");', "   }",
         "   else {", f"      switch (static_cast<{idt}>(paramId)) {{"]
    for p in m.tuning:
        kid = f"k{pascal(p['name'])}"
        S.append(f"      case {idt}::{kid}: {{")
        if p.get("array"):
            mem = m.tmember(p)
            if p.get("rows"):
                S += set_rows_lines(p, where, kid, "         ", [
                    f"if (value != _tunableParams.{mem}) {{", f"   (void) memcpy(_tunableParams.{mem}, value, size);", "}"])
                S += ["         break;", "      }"]
                continue
            S += [f"         size_t expectedSize = {count_bytes(p)};", "         if (size < expectedSize) {",
                  f'            errorCtx.setInvalidParameterError({where}, "Value size smaller than expected for {kid}");',
                  "         }", f"         else if (value != _tunableParams.{mem}) {{",
                  f"            (void) memcpy(_tunableParams.{mem}, value, expectedSize);", "         }",
                  "         else {", "            /* Nothing to do here */", "         }"]
        else:
            n = p["name"]
            S += [f"         if (size < sizeof(params.{n})) {{",
                  f'            errorCtx.setInvalidParameterError({where}, "Value size smaller than expected for {kid}");',
                  "         }", "         else {", f"            (void) memcpy(&params.{n}, value, sizeof(params.{n}));", "         }"]
        S += ["         break;", "      }"]
    arrays = [m.tmember(p) for p in m.tuning if p.get("array")]
    S += [f"      case {idt}::kAll: {{", f"         const {tt} *pParams = static_cast<const {tt} *>(value);",
          f"         if (size < sizeof({tt})) {{",
          f'            errorCtx.setInvalidParameterError({where}, "Value size smaller than expected for kAll");',
          "         }", f"         else if (checkTunableParams(*pParams, {where}, errorCtx)) {{"]
    for p in m.tuning:
        if p.get("array"):
            mem = m.tmember(p)
            S += [f"            if (pParams->{mem} != _tunableParams.{mem}) {{",
                  f"               (void) memcpy(_tunableParams.{mem}, pParams->{mem}, {count_bytes(p)});", "            }"]
    S.append("            params = *pParams;")
    S += [f"            params.{mem} = _tunableParams.{mem};" for mem in arrays]
    S += ["         }", "         else {", "            /* Nothing to do here */", "         }", "         break;", "      }",
          "      default:", f'         errorCtx.setInvalidParameterError({where}, "Invalid paramId");', "         break;",
          "      }", "   }", "", f"   if (errorCtx.isSuccess() && checkTunableParams(params, {where}, errorCtx)) {{"]
    if m.bypass:
        kb = f"k{pascal(m.bypass)}"
        S += leave_bypass(m, f"params.{m.bypass}", "      ")
        S += [f"      if (static_cast<{idt}>(paramId) == {idt}::{kb}) {{",
              "         // Bypass is node local state: the kernel never sees it",
              f"         _tunableParams.{m.bypass} = params.{m.bypass};", "      }",
              "      else {", "         applyTunableParams(params, errorCtx);", "      }"]
    else:
        S.append("      applyTunableParams(params, errorCtx);")
    return S + ["   }", "", "   return errorCtx.isSuccess();"]


def staged_get_body(m):
    """getParams() of a staged node (as the SDK's balanceFader): each case names its size and source, then one
    copy; kAll copies the arrays into the caller's arrays and keeps the caller's pointers."""
    idt, tt, where = m.id_t, f"{m.tune_t}<{m.tune_args}>", f'"{m.cls}::getParams"'
    S = ["   size_t      expectedSize = 0U;", "   const void *pSrc         = nullptr;", "",
         "   if (size == nullptr) {", f'      errorCtx.setNullPointerError({where}, "size pointer is null");', "   }",
         "   else {", f"      switch (static_cast<{idt}>(paramId)) {{"]
    for p in m.tuning:
        S.append(f"      case {idt}::k{pascal(p['name'])}:")
        if p.get("array"):
            S += [f"         expectedSize = {count_bytes(p)};", f"         pSrc         = _tunableParams.{m.tmember(p)};"]
        else:
            n = p["name"]
            S += [f"         expectedSize = sizeof(_tunableParams.{n});", f"         pSrc         = &_tunableParams.{n};"]
        S.append("         break;")
    S += [f"      case {idt}::kAll:", f"         expectedSize = sizeof({tt});", "         break;", "      default:",
          f'         errorCtx.setInvalidParameterError({where}, "Invalid paramId");', "         break;", "      }", "   }", "",
          "   if (errorCtx.isSuccess()) {", "      if (value == nullptr) {",
          f'         errorCtx.setNullPointerError({where}, "value pointer is null");', "      }",
          "      else if (*size < expectedSize) {",
          f'         errorCtx.setInvalidParameterError({where}, "Provided buffer size is too small");', "      }",
          f"      else if (static_cast<{idt}>(paramId) == {idt}::kAll) {{",
          f"         {tt} *pParams = static_cast<{tt} *>(value);"]
    arrays = [p for p in m.tuning if p.get("array")]
    for i, p in enumerate(arrays):
        mem = m.tmember(p)
        S += [f"         {'if' if i == 0 else 'else if'} (pParams->{mem} == nullptr) {{",
              f'            errorCtx.setNullPointerError({where}, "pointer {mem} is null");', "         }"]
    ind = "            " if arrays else "         "
    if arrays:
        S.append("         else {")
    for p in arrays:
        mem = m.tmember(p)
        S += [f"{ind}{m.tmember_type(p)}{mem} = pParams->{mem};", f"{ind}if ({mem} != _tunableParams.{mem}) {{",
              f"{ind}   (void) memcpy({mem}, _tunableParams.{mem}, {count_bytes(p)});", f"{ind}}}"]
    S.append(f"{ind}*pParams = _tunableParams;")
    S += [f"{ind}pParams->{m.tmember(p)} = {m.tmember(p)};" for p in arrays]
    if arrays:
        S.append("         }")
    S += ["      }", "      else if (value != pSrc) {", "         (void) memcpy(value, pSrc, expectedSize);", "      }",
          "      else {", "         /* Nothing to do here */", "      }", "      *size = expectedSize;", "   }", "",
          "   return errorCtx.isSuccess();"]
    return S


def gen_set_get(m):
    S = []
    cls, idt, tt = m.cls, m.id_t, f"{m.tune_t}<{m.tune_args}>"
    count_expr = count_bytes

    # setParams
    S += [f"template <{m.tpl}>",
          f"bool {cls}<{m.targs}>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept", "{"]
    set_body = len(S)     # a staged node (code.applyParams) has its own body from here
    S += ["   if (value == nullptr) {", f'      errorCtx.setNullPointerError("{cls}::setParams", "value pointer is null");',
          "   }", "   else {", f"      switch (static_cast<{idt}>(paramId)) {{"]
    where = f'"{cls}::setParams"'
    for p in m.tuning:
        kid = f"k{pascal(p['name'])}"
        S.append(f"      case {idt}::{kid}: {{")
        if p.get("array") and p.get("rows"):
            S += set_rows_lines(p, where, kid, "         ", [f"memcpy(_tunableParams.{m.tmember(p)}, value, size);"])
        elif p.get("array"):
            S += [f"         size_t expectedSize = {count_expr(p)};", "         if (size < expectedSize) {",
                  f'            errorCtx.setInvalidParameterError({where}, "Value size smaller than expected for {kid}");',
                  "         }", "         else {", f"            memcpy(_tunableParams.{m.tmember(p)}, value, expectedSize);",
                  "         }"]
        else:
            t, n = p["type"], p["name"]
            S += [f"         if (size < sizeof({t})) {{",
                  f'            errorCtx.setInvalidParameterError({where}, "Value size smaller than expected for {kid}");',
                  "         }", "         else {"]
            cond = range_fail(n, p)
            if cond:
                S += [f"            {t} {n};", f"            memcpy(&{n}, value, sizeof({t}));", f"            if ({cond}) {{",
                      f'               errorCtx.setInvalidParameterError({where}, "{n} is out of range");',
                      "            }", "            else {"]
                if n == m.bypass:
                    S += leave_bypass(m, n, "               ")
                S += [f"               _tunableParams.{n} = {n};", "            }"]
            else:
                S.append(f"            memcpy(&_tunableParams.{n}, value, sizeof({t}));")
            S.append("         }")
        S += ["         break;", "      }"]
    # kAll
    S += [f"      case {idt}::kAll: {{", f"         const {tt} *pParams = static_cast<const {tt} *>(value);",
          f"         if (size < sizeof({tt})) {{",
          f'            errorCtx.setInvalidParameterError({where}, "Value size smaller than expected for kAll");',
          "         }"]
    for p in m.tuning:
        if p.get("array"):
            mem = m.tmember(p)
            S += [f"         else if (pParams->{mem} == nullptr) {{",
                  f'            errorCtx.setNullPointerError({where}, "pointer {mem} is null");', "         }"]
        else:
            cond = range_fail(f"pParams->{p['name']}", p)
            if cond:
                S += [f"         else if ({cond}) {{",
                      f'            errorCtx.setInvalidParameterError({where}, "{p["name"]} is out of range");',
                      "         }"]
    S.append("         else {")
    for p in m.tuning:
        if p.get("array"):
            mem = m.tmember(p)
            S += [f"            if (pParams->{mem} != _tunableParams.{mem}) {{",
                  f"               memcpy(_tunableParams.{mem}, pParams->{mem}, {count_expr(p)});", "            }"]
        else:
            if p["name"] == m.bypass:
                S += leave_bypass(m, f"pParams->{p['name']}", "            ")
            S.append(f"            _tunableParams.{p['name']} = pParams->{p['name']};")
    S += ["         }", "         break;", "      }", "      default:",
          f'         errorCtx.setInvalidParameterError({where}, "Invalid paramId");', "         break;", "      }", "   }", "",
          "   return errorCtx.isSuccess();", "}", ""]
    if m.staged:
        S[set_body:] = staged_set_body(m) + ["}", ""]

    # getParams
    where = f'"{cls}::getParams"'
    S += [f"template <{m.tpl}>",
          f"bool {cls}<{m.targs}>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept", "{"]
    get_body = len(S)     # a staged node (code.applyParams) has its own body from here
    # As the SDK's effectBlend: each case names its source and size, then one checked copy
    S += ["   const void *pSrc         = nullptr;", "   size_t      requiredSize = 0U;", "",
          f"   switch (static_cast<{idt}>(paramId)) {{"]
    arrays = [p for p in m.tuning if p.get("array")]
    for p in m.tuning:
        S.append(f"   case {idt}::k{pascal(p['name'])}:")
        if p.get("array"):
            S += [f"      pSrc         = _tunableParams.{m.tmember(p)};", f"      requiredSize = {count_expr(p)};"]
        else:
            S += [f"      pSrc         = &_tunableParams.{p['name']};", f"      requiredSize = sizeof({p['type']});"]
        S.append("      break;")
    S += [f"   case {idt}::kAll:", "      pSrc         = &_tunableParams;", f"      requiredSize = sizeof({tt});",
          "      break;", "   default:", "      /* Nothing to do here */", "      break;", "   }", "",
          "   if (size == nullptr) {", f'      errorCtx.setNullPointerError({where}, "size pointer is null");', "   }",
          "   else if (pSrc == nullptr) {", f'      errorCtx.setInvalidParameterError({where}, "Invalid paramId");', "   }",
          "   else {", "      if (value == nullptr) {", f'         errorCtx.setNullPointerError({where}, "value pointer is null");',
          "      }", "      else if (*size < requiredSize) {",
          f'         errorCtx.setInvalidParameterError({where}, "Value size smaller than expected");', "      }"]
    if arrays:   # kAll keeps the caller's array pointers and copies into them
        S.append(f"      else if (static_cast<{idt}>(paramId) == {idt}::kAll) {{")
        S.append(f"         {tt} *pParams = static_cast<{tt} *>(value);")
        for i, p in enumerate(arrays):
            mem = m.tmember(p)
            S += [f"         {'if' if i == 0 else 'else if'} (pParams->{mem} == nullptr) {{",
                  f'            errorCtx.setNullPointerError({where}, "pointer {mem} is null");', "         }"]
        S.append("         else {")
        for p in arrays:
            mem = m.tmember(p)
            S += [f"            if (pParams->{mem} != _tunableParams.{mem}) {{",
                  f"               memcpy(pParams->{mem}, _tunableParams.{mem}, {count_expr(p)});", "            }"]
        for p in m.tuning:
            if not p.get("array"):
                S.append(f"            pParams->{p['name']} = _tunableParams.{p['name']};")
        S += ["         }", "      }"]
    S += ["      else {", "         memcpy(value, pSrc, requiredSize);", "      }", "      *size = requiredSize;", "   }", "",
          "   return errorCtx.isSuccess();", "}", ""]
    if m.staged:
        S[get_body:] = staged_get_body(m) + ["}", ""]
    return S


# C7x device of each supported SoC: (make DEVICE, silicon version, SoC define, host emulation silicon), as the
# SDK makefiles and CMake (DEVICE_C7524) name them.
SOC_DEVICES = {"am62d": ("am62dx", "7504", "SOC_AM62DX", "C7504"),
               "am275": ("am275x", "7524", "SOC_AM275X", "C7524-MMA2_256")}


def gen_makefile(m):
    """TISP_<comp>.mak, beside the node's .cpp: builds tispwrapper_<comp>, a library holding the
    node and every object of the customer's libraries, so an application links only it. Follows the SDK
    library makefiles (cl7x / ar7x, PROFILE, DEVICE, obj/, lib/); `make host` builds it with g++ for host
    emulation when the intake asks for a host build."""
    b = m.build
    lib = f"tispwrapper_{m.comp}"
    devices = [SOC_DEVICES[s] for s in m.socs if s in SOC_DEVICES] or [SOC_DEVICES["am62d"]]
    socs = [s for s in m.socs if s in SOC_DEVICES] or ["am62d"]
    libs = b.get("thirdPartyLibs") or {}
    host = bool(b.get("hostBuild"))
    dev_cond = []
    for i, (dev, sil, soc, host_sil) in enumerate(devices):
        dev_cond += [f"{'ifeq' if i == 0 else 'else ifeq'} ($(DEVICE), {dev})", f"    SILICON:={sil}",
                     f"    SOC_DEFINE:=-D{soc}"]
        if host:
            dev_cond.append(f"    HOST_SILICON:={host_sil}")
    dev_cond += ["else", f"    $(error DEVICE must be one of: {' '.join(d[0] for d in devices)})", "endif"]
    usage = ["#   make -f TISP_" + m.comp + ".mak [PROFILE=release|debug] [DEVICE=" + "|".join(d[0] for d in devices) + "]"]
    if host:
        usage.append(f"#   make -f TISP_{m.comp}.mak host                  (g++, host emulation)")
    L = [
        "#",
        f"# Generated by tools/tisp_registrator: {lib}, the library of the custom node TISP::{m.ns}::{m.cls}.",
        "# It holds the node and the objects of the customer libraries, so an application links only this one.",
        "#",
        *usage,
        "#",
        "# Runs from any folder. The library goes to custom_modules/lib/<profile>/, where the SDK app picks it up",
        "# when built with ENABLE_CUSTOM=1. Override MCU_PLUS_SDK_PATH, CUSTOM_LIB_PATH, THIRDPARTY_PATH,",
        "# THIRDPARTY_INCLUDE or THIRDPARTY_LIBS_<device> on the command line.",
        "#",
        "",
        "# This module's folder, so every path below works from any cwd",
        "MODULE_DIR:=$(abspath $(dir $(lastword $(MAKEFILE_LIST))))",
        "MODULE_MAK:=$(MODULE_DIR)/$(notdir $(lastword $(MAKEFILE_LIST)))",
        "",
        "# Before imports.mak, which defaults DEVICE to another SoC",
        "PROFILE?=release",
        f"DEVICE?={devices[0][0]}",
        "MCU_PLUS_SDK_PATH?=$(abspath $(MODULE_DIR)/../../packages/mcu_plus_sdk)",
        "include $(MCU_PLUS_SDK_PATH)/imports.mak",
        "",
        "XLIB_PATH?=$(MCU_PLUS_SDK_PATH)/source",
        "TISP_PATH?=$(MCU_PLUS_SDK_PATH)/source/tisp",
        "",
        "# Customer library: headers + one prebuilt archive per device (built by its own makefile)",
    ]
    _tp_raw = b.get("thirdPartyInclude") or ""
    tp_include_paths = ([p.strip() for p in _tp_raw if isinstance(_tp_raw, list)]
                        if isinstance(_tp_raw, list)
                        else [p.strip() for p in _tp_raw.split() if p.strip()])
    tp_include = " ".join(tp_include_paths)
    m_tp = None
    for _p in tp_include_paths:
        m_tp = re.search(r"thirdparty/([^/]+)", _p)
        if m_tp:
            break
    if not m_tp:
        for lp in libs.values():
            for path in (lp if isinstance(lp, list) else [lp]):
                m_tp = re.search(r"thirdparty/([^/]+)", path or "")
                if m_tp:
                    break
            if m_tp:
                break
    def _lib_paths(val):
        """Normalise a thirdPartyLibs/hostLibs value to a list of path strings."""
        if not val:
            return []
        return val if isinstance(val, list) else [val]

    if m_tp:
        helper = m_tp.group(1)
        L.append(f"THIRDPARTY_PATH?=$(abspath $(MODULE_DIR)/../thirdparty/{helper})")
        if tp_include_paths:
            mapped_inc = []
            for _ip in tp_include_paths:
                _m = re.search(rf"thirdparty/{re.escape(helper)}/(.+)", _ip)
                mapped_inc.append(f"$(THIRDPARTY_PATH)/{_m.group(1)}" if _m else _ip)
            L.append(f"THIRDPARTY_INCLUDE?={' '.join(mapped_inc)}")
        else:
            L.append("THIRDPARTY_INCLUDE?=$(THIRDPARTY_PATH)/includes")
        for soc, d in zip(socs, devices):
            dev_libs = _lib_paths(libs.get(soc))
            mapped = []
            for p in dev_libs:
                # Rewrite paths that live under thirdparty/{helper}/... to use $(THIRDPARTY_PATH)
                m2 = re.search(rf"thirdparty/{re.escape(helper)}/(.+)", p)
                if m2:
                    mapped.append(f"$(THIRDPARTY_PATH)/{m2.group(1)}")
                else:
                    mapped.append(p)
            if not mapped:
                mapped = [f"$(THIRDPARTY_PATH)/lib/{d[0]}/lib{helper}.release.a"]
            L.append(f"THIRDPARTY_LIBS_{d[0]}?={' '.join(mapped)}")
    else:
        L.append(f"THIRDPARTY_INCLUDE?={tp_include or '.'}")
        for soc, d in zip(socs, devices):
            L.append(f"THIRDPARTY_LIBS_{d[0]}?={' '.join(_lib_paths(libs.get(soc)))}")
    L += ["THIRDPARTY_LIBS:=$(THIRDPARTY_LIBS_$(DEVICE))"]
    if host:
        host_libs = b.get("hostLibs") or {}
        if isinstance(host_libs, dict):
            for soc, d in zip(socs, devices):
                L.append(f"HOST_LIBS_{d[0]}?={' '.join(_lib_paths(host_libs.get(soc)))}")
            L += ["HOST_LIBS:=$(HOST_LIBS_$(DEVICE))"]
        else:
            L.append(f"HOST_LIBS?={host_libs or ''}")
    L += [
        "",
        "CG_TOOL_ROOT=$(CGT_TI_C7000_PATH)",
        "CC=$(CG_TOOL_ROOT)/bin/cl7x",
        "AR=$(CG_TOOL_ROOT)/bin/ar7x",
        "",
        *dev_cond,
        "",
        f"LIBNAME:={m.cls}_C$(SILICON).lib",
        f"CPPFILES:=TISP_{m.comp}.cpp",
        "",
    ]
    L += [
        "# Module folder first, so its node header wins over any copy in the SDK.",
        "# $(TISP_PATH)/src resolves the node's <common/...> includes to the SDK's private headers.",
        "INCLUDES:= \\",
        "    -I$(MODULE_DIR) \\",
        "    -I$(CG_TOOL_ROOT)/include \\",
        "    -I$(MCU_PLUS_SDK_PATH)/source \\",
        "    -I$(MCU_PLUS_SDK_PATH)/source/kernel/freertos/FreeRTOS-Kernel/include \\",
        "    -I$(MCU_PLUS_SDK_PATH)/source/kernel/freertos/portable/TI_CGT/DSP_C75X \\",
        "    -I$(MCU_PLUS_SDK_PATH)/source/kernel/freertos/config/$(DEVICE)/c75x \\",
        "    -I$(XLIB_PATH)/audiolib/src \\",
        "    -I$(XLIB_PATH)/dsplib/src \\",
        "    -I$(XLIB_PATH)/fftlib/src \\",
        "    -I$(XLIB_PATH)/mathlib/src \\",
        "    -I$(TISP_PATH)/includes \\",
        "    -I$(TISP_PATH)/src \\",
        "    -I$(TISP_PATH)/src/common \\",
        "    -I$(TISP_PATH)/src/AUDIOLIB \\",
        "    -I$(TISP_PATH)/src/DSPLIB \\",
        "    -I$(TISP_PATH)/src/FFTLIB \\",
        "    -I$(TISP_PATH)/src/MATHLIB \\",
        "    $(addprefix -I,$(THIRDPARTY_INCLUDE)) \\",
    ]
    L += [
        "",
        "DEFINES:=-DMCU_PLUS_SDK -DBUILD_C7X_1 -DBUILD_C7X $(SOC_DEFINE) -DDMA_UTILS_STANDALONE",
        "",
        "CFLAGS_common:=-mv$(SILICON) -q -mo -pden -pds=238 -pds=880 -pds1110 --disable_inlining -ea.se71 \\",
        "    --emit_warnings_as_errors --diag_suppress=770 --diag_suppress=69 --diag_suppress=70 --diag_suppress=35000 \\",
        "    --c++14",
        "CFLAGS_debug:=-Dxdc_target_name__=C71 -D_DEBUG_=1 --opt_level=0 --symdebug:dwarf",
        "CFLAGS_release:=-Dxdc_target_name__=C71 --opt_level=3 --symdebug:none",
        "CPPFLAGS:=$(CFLAGS_common) $(CFLAGS_$(PROFILE))",
        "ARFLAGS:=rq",
        "",
    ]
    L += [
        "# Shared output folder of all custom modules: <base>/lib/<profile>/ (the device is in the name: _C7504 am62dx, _C7524 am275x)",
        "ifeq ($(notdir $(patsubst %/,%,$(dir $(MODULE_DIR)))),tisp)",
        "CUSTOM_LIB_PATH?=$(abspath $(MODULE_DIR)/../../lib)",
        "else",
        "CUSTOM_LIB_PATH?=$(abspath $(MODULE_DIR)/../lib)",
        "endif",
        "LIBDIR:=$(CUSTOM_LIB_PATH)/$(PROFILE)",
        f"OBJDIR:=$(MODULE_DIR)/obj/$(DEVICE)/ti-c7000/$(PROFILE)/c75x/{lib}/",
        "THIRDPARTY_OBJDIR:=$(OBJDIR)thirdparty/",
        "OBJS:=$(CPPFILES:%.cpp=%.obj)",
        "",
        "vpath %.cpp $(MODULE_DIR)",
        "vpath %.obj $(OBJDIR)",
    ]
    L += [
        "",
        "$(OBJDIR)/%.obj %.obj: %.cpp",
        "\t@echo  Compiling: $(LIBNAME): $<",
        "\t$(CC) $(CPPFLAGS) $(INCLUDES) $(DEFINES) -ppd=$(OBJDIR)/$(basename $@).d -ppa -fr=$(OBJDIR)/ -fp=$(abspath $<)",
        "",
        "all: $(LIBDIR)/$(LIBNAME)",
        "",
        "# Extract one customer library into its own subfolder to avoid object-file name collisions",
        "define THIRDPARTY_EXTRACT",
        "\t$(MKDIR) $(THIRDPARTY_OBJDIR)$(basename $(notdir $(1)))",
        "\tcd $(THIRDPARTY_OBJDIR)$(basename $(notdir $(1))) && $(AR) x $(abspath $(1))",
        "",
        "endef",
        "",
        "$(LIBDIR)/$(LIBNAME): $(OBJS) $(THIRDPARTY_LIBS) | $(LIBDIR) $(THIRDPARTY_OBJDIR)",
        "\t@echo  Archiving: $(LIBNAME) to $@ ...",
        "\t$(RM) $@",
        "\t$(AR) $(ARFLAGS) $@ $(addprefix $(OBJDIR), $(OBJS))",
        "ifneq ($(strip $(THIRDPARTY_LIBS)),)",
        "\t$(RMDIR) $(THIRDPARTY_OBJDIR)",
        "\t$(MKDIR) $(THIRDPARTY_OBJDIR)",
        "\t$(foreach tplib,$(THIRDPARTY_LIBS),$(call THIRDPARTY_EXTRACT,$(tplib)))",
        "\t$(MAKE) --no-print-directory -f $(MODULE_MAK) thirdparty-merge PROFILE=$(PROFILE) DEVICE=$(DEVICE)",
        "endif",
        "\t@echo  Archiving: $(LIBNAME) Done !!!",
        "",
        "# A sub-make, so the wildcard sees the objects extracted above",
        "thirdparty-merge:",
        "\t$(AR) $(ARFLAGS) $(LIBDIR)/$(LIBNAME) $(wildcard $(THIRDPARTY_OBJDIR)*/*.o*)",
        "",
    ]
    L += [
        "# A missing customer library: say how to build it instead of \"No rule to make target\"",
        "$(THIRDPARTY_LIBS):",
        "\t$(error Customer library $@ not found. Build it first: make -C $(THIRDPARTY_PATH) DEVICES=$(DEVICE) PROFILE=$(PROFILE))",
        "",
        "clean:",
        "\t@echo  Cleaning: $(LIBNAME) ...",
        "\t$(RMDIR) $(OBJDIR)",
        "\t$(RM) $(LIBDIR)/$(LIBNAME)",
        "",
        "scrub:",
        "\t-$(RMDIR) $(MODULE_DIR)/obj/",
        f"\t-$(RM) $(CUSTOM_LIB_PATH)/*/{m.cls}_C*.lib",
        "",
    ]
    phony = ["all", "clean", "scrub", "thirdparty-merge"]
    if host:
        phony.append("host")
        L += [
            "# Host emulation build: g++ with the C7x host emulation headers",
            "HOST_CXX?=g++",
            "HOST_AR?=ar",
            f"HOST_LIBNAME:={lib}.host.a",
            f"HOST_OBJDIR:=obj/host/{lib}/",
            "HOST_DEFINES:=$(DEFINES) -D_HOST_BUILD -DHOST_EMULATION -D__C$(SILICON)__ -DC7X",
            "",
            "host: $(LIBDIR)/$(HOST_LIBNAME)",
            "",
            "$(LIBDIR)/$(HOST_LIBNAME): $(CPPFILES) $(HOST_LIBS) | $(LIBDIR)",
            "ifneq ($(strip $(HOST_LIBS)),)",
            "\t$(RMDIR) $(HOST_OBJDIR)",
            "\t$(MKDIR) $(HOST_OBJDIR)",
            "else",
            "\t$(MKDIR) $(HOST_OBJDIR)",
            "endif",
            "\t$(HOST_CXX) -std=c++14 -c $(filter-out -I$(CG_TOOL_ROOT)/include,$(INCLUDES)) \\",
            "\t    -I$(CG_TOOL_ROOT)/host_emulation/include/$(HOST_SILICON) $(HOST_DEFINES) $< -o $(HOST_OBJDIR)TISP_" + m.comp + ".o",
            "\t$(RM) $@",
            "ifneq ($(strip $(HOST_LIBS)),)",
            "\t$(foreach hlib,$(HOST_LIBS),$(MKDIR) $(HOST_OBJDIR)$(basename $(notdir $(hlib))) && cd $(HOST_OBJDIR)$(basename $(notdir $(hlib))) && $(HOST_AR) x $(abspath $(hlib)) && cd $(CURDIR);)",
            "\t$(HOST_AR) rcs $@ $(HOST_OBJDIR)*.o $(HOST_OBJDIR)*/*.o*",
            "else",
            "\t$(HOST_AR) rcs $@ $(HOST_OBJDIR)*.o",
            "endif",
            "",
        ]
    L += [
        "$(OBJS): | $(OBJDIR)",
        "",
        "$(LIBDIR) $(OBJDIR) $(THIRDPARTY_OBJDIR):",
        "\t$(MKDIR) $@",
        "",
        ".PHONY: " + " ".join(phony),
        "",
        "-include $(addprefix $(OBJDIR)/, $(OBJS:%.obj=%.d))",
        "",
    ]
    return "\n".join(L)


# Buffers of different element types (inputs of their own type; outputs of T and TOut): TISP_checkBufDescList checks a list against one type, so the
# constructor checks the count and then each buffer as a one-buffer list of its own type.
BUF_CHECKS = [
    "/**",
    " * @brief Checks that @p pBufs holds @p numBufs buffers; each is then checked as its own element type.",
    " */",
    "static bool TISP_checkBufCount(const TISP_BufDescList *pBufs,",
    "                                  size_t                  numBufs,",
    "                                  const char             *funcName,",
    "                                  ErrorCtxt              &errorCtx) noexcept",
    "{",
    "   if (!errorCtx.isSuccess()) {",
    "      /* Nothing to do here: an earlier check already failed */",
    "   }",
    "   else if (pBufs == nullptr) {",
    "      errorCtx.setNullPointerError(funcName, \"buffer descriptor list is null\");",
    "   }",
    "   else if (pBufs->numBufs != numBufs) {",
    "      errorCtx.setInvalidParameterError(funcName, \"unexpected number of buffers\");",
    "   }",
    "   else if (pBufs->pDesc == nullptr) {",
    "      errorCtx.setNullPointerError(funcName, \"buffer descriptor array is null\");",
    "   }",
    "   else {",
    "      /* Nothing to do here */",
    "   }",
    "   return errorCtx.isSuccess();",
    "}",
    "",
    "/**",
    " * @brief Checks buffer @p index of @p pBufs as element type @p U.",
    " */",
    "template <typename U>",
    "static bool TISP_checkBufAt(const TISP_BufDescList *pBufs,",
    "                                size_t                  index,",
    "                                const char             *funcName,",
    "                                ErrorCtxt              &errorCtx) noexcept",
    "{",
    "   const TISP_BufDescList one = {&pBufs->pDesc[index], 1U}; // NOLINT(MISRA.PTR.ARITH)",
    "   return TISP_checkBufDescList<U>(&one, 1U, 1U, funcName, errorCtx);",
    "}",
    "",
]


def gen_source(m):
    cls = m.cls
    head = m.includes if m.includes.strip() else default_includes(m.comp, m.lib_key, m.uses)
    L = [LICENSE, *[line.rstrip() for line in head.replace("\t", "   ").strip("\n").splitlines()], ""]
    sizes = [str(m.scratch.get("minBytes") or "")] + [str(p.get("count") or "") for p in m.config + m.tuning]
    sizes += [str(a) for p in m.tuning for a in (p.get("rows") or {}).get("allowed", [])]
    helpers = [d for name, d in SIZE_HELPERS.values() if any(f"{name}(" in e for e in sizes)]
    if helpers:
        L += ["namespace {", ""] + [x for d in helpers for x in d + [""]] + ["} // namespace", ""]
    L += ["namespace TISP {", f"namespace {m.ns} {{", ""]
    if m.mixed_out or m.mixed_in:
        L += BUF_CHECKS
    # Same order as the member declarations in the header
    init = ["_in{}", "_inputs{}"] if m.multi_in else ["_in{}"] if m.has_in else []
    init += ["_numInputs(0U)"] if m.var_in else []
    init += ["_out{}", "_outputs{}"] if m.multi_out else ["_out{}"] if m.has_out else []
    init += ["_numOutputs(0U)"] if m.var_out else []
    init += [f"_{st['name']}{{}}" for st in m.states]
    if m.scratch_req:
        init += ["_scratch(nullptr)", "_scratchBytes(0U)"]
    if m.config:
        init.append("_config{}")
    if m.tuning:
        init.append("_tunableParams{}")
        init += [f"{rows_member(p)}({p['rows']['initial']})" for p in m.tuning if p.get("rows")]

    indent = " " * (len(cls) * 2 + 7)
    L += [f"template <{m.tpl}>", f"{cls}<{m.targs}>::{cls}({param_list(ctor_params(m), indent)}",
          *([f"    : {', '.join(init)}"] if init else []), "{", "   _nodeInfo.setName(nodeName);", "   _nodeInfo.nodeId = nodeId;", ""]
    L += gen_ctor_body(m)
    L += ["}", ""]
    if m.staged:
        L += gen_check_apply(m)

    # Address accessors
    if m.multi_in:
        L += [f"template <{m.tpl}> void *{cls}<{m.targs}>::getInputAddr(size_t index) const noexcept", "{",
              f"   return (index < {m.count_in}) ? _inputs[index] : nullptr;", "}", "",
              f"template <{m.tpl}> size_t {cls}<{m.targs}>::getNumInputs() const noexcept {{ return {m.count_in}; }}", ""]
    elif m.has_in:
        L += [f"template <{m.tpl}> void *{cls}<{m.targs}>::getInputAddr(size_t index) const noexcept", "{",
              "   return (index == 0) ? _in.pBuf : nullptr;", "}", "",
              f"template <{m.tpl}> size_t {cls}<{m.targs}>::getNumInputs() const noexcept {{ return 1; }}", ""]
    if m.multi_out:
        L += [f"template <{m.tpl}> void *{cls}<{m.targs}>::getOutputAddr(size_t index) const noexcept", "{",
              f"   return (index < {m.count_out}) ? _outputs[index] : nullptr;", "}", "",
              f"template <{m.tpl}> size_t {cls}<{m.targs}>::getNumOutputs() const noexcept {{ return {m.count_out}; }}", ""]
    elif m.has_out:
        L += [f"template <{m.tpl}> void *{cls}<{m.targs}>::getOutputAddr(size_t index) const noexcept", "{",
              "   return (index == 0) ? _out.pBuf : nullptr;", "}", "",
              f"template <{m.tpl}> size_t {cls}<{m.targs}>::getNumOutputs() const noexcept {{ return 1; }}", ""]

    # setAddr: one block per mode, as most SDK nodes (gainNCh, muteNCh, typeConversion) write it
    if m.multi_in:
        set_in = [f"      for (size_t i = 0U; i < {m.count_in}; i++) {{", "         _in[i].pBuf = addr.src[i];",
                  "         _inputs[i]  = addr.src[i];", "      }"]
    elif m.has_in:
        set_in = ["      _in.pBuf = addr.src[0];"]
    else:
        set_in = []
    if m.multi_out:
        set_out = [f"      for (size_t i = 0U; i < {m.count_out}; i++) {{", "         _out[i].pBuf = addr.dst[i];",
                   "         _outputs[i]  = addr.dst[i];", "      }"]
    elif m.has_out:
        set_out = ["      _out.pBuf = addr.dst[0];"]
    else:
        set_out = []
    in_out = (["      _in.pBuf  = addr.src[0];", "      _out.pBuf = addr.dst[0];"]
              if not (m.multi_in or m.multi_out) else set_in + set_out)
    L += [f"template <{m.tpl}> void {cls}<{m.targs}>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept", "{"]
    if m.inplace:   # one buffer: whichever side the address arrives on rebinds both descriptors
        L += ["   void *pBuf = ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) ? addr.src[0] : addr.dst[0];",
              "   _in.pBuf   = pBuf;", "   _out.pBuf  = pBuf;", "}", ""]
    elif m.has_in and m.has_out:
        L += ["   if (mode == kAddrModeIn) {", *set_in, "   }", "   if (mode == kAddrModeOut) {", *set_out, "   }", "",
              "   if (mode == kAddrModeInOut) {", *in_out, "   }", "}", ""]
    else:   # one side only (as whiteNoise): that side's modes, and the address array of the other is never read
        mode_in, mode_out = ("kAddrModeIn", "kAddrModeOut")
        only, body = (mode_in, set_in) if m.has_in else (mode_out, set_out)
        L += [f"   if ((mode == {only}) || (mode == kAddrModeInOut)) {{", *body, "   }", "}", ""]

    if m.bypass and not (m.has_in and m.has_out):
        raise SpecError("parameters.bypass copies the input to the output: the node needs both")
    if m.bypass:
        L += [
            f"template <{m.tpl}> void {cls}<{m.targs}>::bypassCopy() noexcept",
            "{",
            "   const size_t rowBytes = _in.width * sizeof(T);",
            "",
            "   if (_in.pBuf != _out.pBuf) {",
            "      if ((_in.pitchBytes == rowBytes) && (_out.pitchBytes == rowBytes)) {",
            "         (void) memcpy(_out.pBuf, _in.pBuf, rowBytes * _in.height);",
            "      }",
            "      else {",
            "         uint8_t       *pDst = static_cast<uint8_t *>(_out.pBuf);",
            "         const uint8_t *pSrc = static_cast<const uint8_t *>(_in.pBuf);",
            "",
            "         for (size_t i = 0; i < _in.height; i++) {",
            "            (void) memcpy(&pDst[i * _out.pitchBytes], &pSrc[i * _in.pitchBytes], rowBytes); // NOLINT(MISRA.PTR.ARITH)",
            "         }",
            "      }",
            "   }",
            "}",
            "",
        ]

    # exec
    L += [f"template <{m.tpl}> void {cls}<{m.targs}>::exec() noexcept", "{"]
    if m.bypass:
        L += [f"   if (_tunableParams.{m.bypass} != 0U) {{",
              "      bypassCopy();",
              "   }",
              "   else {"]
        L += reindent(m.exec_code, "      ")
        L.append("   }")
    else:
        L += reindent(m.exec_code, "   ")
    L += ["}", ""]

    if m.cleared_states:
        L += gen_clean_states(m)
    if m.tuning:
        L += gen_set_get(m)
    L += [f"template class {cls}<{', '.join(inst)}>;" for inst in m.instances]
    L += ["", f"}} // namespace {m.ns}", "} // namespace TISP", ""]
    return "\n".join(L)


def gen_overview(m, files):
    e = html.escape

    def table(head, rows):
        if not rows:
            return '<p class="none">None</p>'
        th = "".join(f"<th>{e(h)}</th>" for h in head)
        tr = "".join("<tr>" + "".join(f"<td>{c}</td>" for c in r) + "</tr>" for r in rows)
        return f"<table><thead><tr>{th}</tr></thead><tbody>{tr}</tbody></table>"

    def code(x):
        return f"<code>{e(str(x))}</code>" if str(x) else "&mdash;"

    info_rows = [("Component", code(m.comp)), ("Class", code(f"TISP::{m.ns}::{m.cls}<{m.targs}>")),
                 ("Namespace", code(f"TISP::{m.ns}") + f" ({e(m.lib_key)})"),
                 ("Uses libraries", ", ".join(code(LIBRARY_INFO[u]["prefix"]) for u in m.uses) or "none (custom kernel)"),
                 ("Description", e(m.desc) or "&mdash;"),
                 ("Data types", ", ".join(code(t) for t in m.types)
                  + (f"; outputs (TOut) {', '.join(code(t) for t in m.out_types)}" if m.out_types else "")
                  + "".join(f"; outputs ({x['name']}) {', '.join(code(t) for t in x['dataTypes'])}"
                            for x in m.extra_out)),
                 ("Supported SoCs", ", ".join(e(s.upper()) for s in m.socs) or "&mdash;")]
    sig = f"{m.cls}(" + ",\n     ".join(f"{t.strip()} {n}" if not t.endswith(("*", "&")) else f"{t}{n}"
                                        for t, n in ctor_params(m)) + ");"
    io_rows = ([("src[i], i &lt; _numInputs", e(m.inputs[0]["layout"]), e(m.inputs[0].get("description", "")))]
               if m.var_in else
               [(f"src[{i}]", e(b["layout"]), e(b.get("description", ""))) for i, b in enumerate(m.inputs)])
    out_rows = ([("dst[i], i &lt; _numOutputs", e(m.outputs[0]["layout"]), e(m.outputs[0].get("description", "")))]
                if m.var_out else
                [(f"dst[{i}]", e(b["layout"]), e(b.get("description", ""))) for i, b in enumerate(m.outputs)])

    def side_count(n, variadic, cap):
        if n == 0:
            return "none"
        return f"1 to {cap} buffers, one per stream" if variadic else f"{n} buffer{'s' if n > 1 else ''}"

    def flow_boxes(prefix, bufs, variadic):
        if not bufs:    # no buffers on this side: no box (and no arrow, see flow_in / flow_out)
            return ""
        if variadic:
            layout = e(bufs[0]["layout"]) if bufs else "any"
            return f'<div class="flow-col"><div class="box">{prefix} 1 &middot; {layout}</div><div class="box">{prefix} 2 &middot; {layout}</div><div class="flow-dots">&vellip;</div><div class="box">{prefix} N &middot; {layout}</div></div>'
        if len(bufs) > 1:
            boxes = "".join(f'<div class="box">{prefix} {i + 1} &middot; {e(b["layout"])}</div>' for i, b in enumerate(bufs))
            return f'<div class="flow-col">{boxes}</div>'
        layout = e(bufs[0]["layout"]) if bufs else "any"
        return f'<div class="box">{prefix} &middot; {layout}</div>'

    arrow = '<span class="arrow">&rarr;</span>'
    flow_in = flow_boxes("Input", m.inputs, m.var_in) + (f"\n{arrow}" if m.has_in else "")
    flow_out = (f"{arrow}\n" if m.has_out else "") + flow_boxes("Output", m.outputs, m.var_out)

    st_rows = [(f"pStates->pDesc[{i}]", code(f"_{s['name']}"), e(s.get("description", ""))) for i, s in
               enumerate(m.states)]
    sc = m.scratch
    scratch = (table(["Required", "Minimum bytes", "Description"],
                     [("yes", code(sc.get("minBytes") or ""), e(sc.get("description", "")))])
               if m.scratch_req else '<p class="none">Not used</p>')
    if not m.states and not m.scratch_req:
        mem_body = '<p class="none">No state or scratch buffers required</p>'
    else:
        mem_body = (f'<h3>State buffers{" (pStates)" if m.states else ""}</h3>{table(["Descriptor", "Member", "Description"], st_rows)}'
                    f'<h3>Scratch buffer{" (pScratch)" if m.scratch_req else ""}</h3>{scratch}')

    cfg_rows = [(code(m.tmember_type(p)), code(m.tmember(p)),
                 code("caller-owned" if p.get("array") else p.get("default", "")),
                 code(p.get("min", "")), code(p.get("max", "")), e(member_doc(p))) for p in m.config]
    tun_rows = []
    for i, p in enumerate(m.tuning):
        kind = f"array[{e(p['count'])}]" if p.get("array") else "scalar"
        tun_rows.append((code(f"k{pascal(p['name'])} = {i}"), code(m.tmember_type(p)), code(m.tmember(p)), kind,
                         code(p.get("default", "") if not p.get("array") else "caller-owned"),
                         e(member_doc(p))))
    if m.tuning:
        tun_rows.append((code(f"kAll = {len(m.tuning)}"), code(f"{m.tune_t}<{m.tune_args}>"), "&mdash;", "struct", "&mdash;",
                         "All tunable params in one call"))
    params_body = ""
    if not m.config and not m.tuning:
        params_body = '<p class="none">No config or tunable parameters</p>'
    else:
        if m.config:
            params_body += f'<h3>Configuration ({e(m.build_ref)}, via pConfig)</h3>{table(["Type", "Name", "Default", "Min", "Max", "Description"], cfg_rows)}'
        if m.tuning:
            params_body += f'<h3>Tuning ({e(m.tune_t + "<" + m.tune_args + ">")}, via pDefaultTunableParams and setParams / getParams)</h3>{table(["ParamId", "Type", "Member", "Kind", "Default", "Description"], tun_rows)}'

    file_rows = [(code(f), e(d)) for f, d in files]

    def block(title, text):
        return (f"<h3>{e(title)}</h3><pre>{e(text.strip())}</pre>" if (text or "").strip()
                else f'<h3>{e(title)}</h3><p class="none">No code supplied</p>')

    code_snippets = block("Includes", m.includes or default_includes(m.comp, m.lib_key, m.uses))
    has_custom = bool((m.ctor_code or "").strip() or (m.exec_code or "").strip() or (m.apply_code or "").strip())
    if has_custom:
        if (m.ctor_code or "").strip():
            code_snippets += block("Constructor", m.ctor_code)
        if (m.exec_code or "").strip():
            code_snippets += block("Process", m.exec_code)
        if (m.apply_code or "").strip():
            code_snippets += block("Apply runtime parameters", m.apply_code)

    return f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{e(m.cls)} node overview</title>
<style>
:root {{ --bg:#f7f8fa; --card:#ffffff; --fg:#1d232b; --muted:#5a6573; --line:#dde2e8; --accent:#c8102e; --code:#eef1f5; }}
@media (prefers-color-scheme: dark) {{
  :root {{ --bg:#14171b; --card:#1c2026; --fg:#e6e9ee; --muted:#9aa4b1; --line:#2c323a; --accent:#ff5a6e; --code:#252a31; }}
}}
* {{ box-sizing:border-box; }}
body {{ margin:0; background:var(--bg); color:var(--fg); font:15px/1.5 system-ui,-apple-system,"Segoe UI",sans-serif; }}
main {{ max-width:1000px; margin:0 auto; padding:24px 16px 48px; }}
h1 {{ margin:0 0 4px; font-size:26px; }} h1 span {{ color:var(--accent); }}
.sub {{ color:var(--muted); margin:0 0 24px; }}
section {{ background:var(--card); border:1px solid var(--line); border-radius:10px; padding:16px 20px; margin:0 0 16px; }}
h2 {{ font-size:17px; margin:0 0 12px; }} h3 {{ font-size:14px; margin:16px 0 6px; color:var(--muted); }}
table {{ width:100%; border-collapse:collapse; font-size:14px; }}
th, td {{ text-align:left; padding:6px 8px; border-bottom:1px solid var(--line); vertical-align:top; }}
th {{ color:var(--muted); font-weight:600; }}
code, pre {{ font-family:ui-monospace,"Cascadia Code",Consolas,monospace; font-size:13px; }}
code {{ background:var(--code); padding:1px 5px; border-radius:4px; }}
pre {{ background:var(--code); padding:12px; border-radius:8px; overflow-x:auto; margin:0; }}
.none {{ color:var(--muted); margin:0; }}
.flow {{ display:flex; gap:12px; align-items:center; flex-wrap:wrap; }}
.flow-col {{ display:flex; flex-direction:column; gap:6px; }}
.flow-dots {{ text-align:center; color:var(--muted); font-size:16px; line-height:1; }}
.box {{ border:1px solid var(--line); border-radius:8px; padding:8px 12px; background:var(--code); }}
.node {{ border:2px solid var(--accent); font-weight:600; text-align:center; }}
.arrow {{ color:var(--muted); }}
@media (max-width:640px) {{ th:nth-child(n+4), td:nth-child(n+4) {{ display:none; }} }}
</style>
</head>
<body>
<main>
<h1><span>{e(m.cls)}</span> node</h1>
<p class="sub">Generated by tools/tisp_registrator &middot; TISP common node API</p>

<section><h2>Overview</h2>{table(["Field", "Value"], info_rows)}</section>

<section><h2>Data flow</h2>
<div class="flow">
{flow_in}
<div class="box node">{e(m.cls)}{"<br><small>states: " + e(", ".join(s["name"] for s in m.states)) + "</small>" if m.states else ""}</div>
{flow_out}
</div></section>

<section><h2>Constructor</h2><pre>{e(sig)}</pre></section>
<section><h2>Inputs and outputs</h2>
<h3>Inputs (pInputs, {side_count(m.n_in, m.var_in, m.cap_in)})</h3>{table(["Slot", "Layout", "Description"], io_rows)}
<h3>Outputs (pOutputs, {side_count(m.n_out, m.var_out, m.cap_out)})</h3>{table(["Slot", "Layout", "Description"], out_rows)}
</section>
<section><h2>Parameters</h2>{params_body}</section>
<section><h2>Memory requirements</h2>{mem_body}</section>
<section><h2>Inserted code</h2>{code_snippets}</section>
<section><h2>Generated files</h2>{table(["File", "Contents"], file_rows)}</section>
</main>
</body>
</html>
"""


def find_clang_format(explicit):
    if explicit:
        return explicit
    found = shutil.which("clang-format")
    if found:
        return found
    vs = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin\clang-format.exe"
    return vs if os.path.exists(vs) else None


def detect_newline(tisp_root):
    if not tisp_root:
        return "\n"
    probe = os.path.join(tisp_root, "includes", "TISP_common.hpp")
    try:
        with open(probe, "rb") as fh:
            return "\r\n" if b"\r\n" in fh.read(4096) else "\n"
    except OSError:
        return "\n"


def default_tisp_root():
    """The repository the tool sits in (tools/tisp_registrator/generators/kernel_generator), which holds includes/ and src/."""
    return str(pathlib.Path(__file__).resolve().parents[4])


def format_code(text, filename, cf, style):
    """Run clang-format on text (via stdin); returns (text, applied)."""
    if not cf or not style or not os.path.exists(style):
        return text, False
    res = subprocess.run([cf, f"--style=file:{os.path.abspath(style)}", f"--assume-filename={filename}"], input=text,
                         capture_output=True, text=True, encoding="utf-8")
    if res.returncode != 0:
        raise SpecError(f"clang-format failed: {res.stderr.strip()}")
    return res.stdout, True


def render(spec, cf=None, style=None):
    """Validate the spec and render all files in memory. Returns a dict for preview or writing."""
    validate(spec)
    m = Model(spec)
    hpp_rel = f"includes/TISP_{m.comp}.hpp"
    cpp_rel = f"src/{m.ns}/TISP_{m.comp}.cpp"
    files = [(hpp_rel, "Node class, Config / TunableParams structs, ParamId enum"),
             (cpp_rel, "Constructors, setAddr, exec, setParams / getParams, instantiations")]
    hpp, fmt_h = format_code(gen_header(m), f"TISP_{m.comp}.hpp", cf, style)
    cpp, fmt_c = format_code(gen_source(m), f"TISP_{m.comp}.cpp", cf, style)
    warnings = []
    if len(m.desc) > 200:
        warnings.append("description is long; keep @details to 2 short lines")
    if not m.exec_code.strip():
        warnings.append("exec() is empty; supply the kernel call in code.exec")
    if not m.staged and m.apply_code.strip():
        warnings.append("Apply runtime parameters code is unused: the node has no runtime parameters")
    out ={"model": m, "hpp_rel": hpp_rel, "cpp_rel": cpp_rel, "hpp": hpp, "cpp": cpp,
           "overview": gen_overview(m, files), "formatted": fmt_h and fmt_c, "warnings": warnings}
    if m.build is not None:
        out["mak_rel"] = f"src/{m.ns}/TISP_{m.comp}.mak"
        out["mak"] = gen_makefile(m)
    return out


def write_text(path, text, newline):
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as fh:
        fh.write(text.replace("\r\n", "\n").replace("\n", newline))


def write_rendered(r, root, overview_dir, newline, force):
    hpp = os.path.join(root, *r["hpp_rel"].split("/"))
    cpp = os.path.join(root, *r["cpp_rel"].split("/"))
    overview = os.path.join(overview_dir, f"TISP_{r['model'].comp}_overview.html")
    mak = os.path.join(root, *r["mak_rel"].split("/")) if "mak" in r else None
    for path in (hpp, cpp, mak):
        if path and os.path.exists(path) and not force:
            raise SpecError(f"{path} exists; use --force to overwrite")
    write_text(hpp, r["hpp"], newline)
    write_text(cpp, r["cpp"], newline)
    write_text(overview, r["overview"], "\n")
    if mak:
        write_text(mak, r["mak"], "\n")         # make needs LF
    return [hpp, cpp, overview] + ([mak] if mak else [])


def register_include(tisp_root, comp, newline):
    path = os.path.join(tisp_root, "includes", "tisp.hpp")
    with open(path, encoding="utf-8", newline="") as fh:
        text = fh.read()
    line = f'#include "TISP_{comp}.hpp"'
    if line in text:
        return False
    lines = text.splitlines(keepends=True)
    includes = [i for i, l in enumerate(lines) if re.match(r'#include "TISP_[^/"]+\.hpp"', l)]
    if not includes:
        raise SpecError("could not find the TISP_*.hpp include list in includes/tisp.hpp")
    pos = includes[-1] + 1
    for i in includes:
        if lines[i].strip().lower() > line.lower():
            pos = i
            break
    lines.insert(pos, line + newline)
    with open(path, "w", encoding="utf-8", newline="") as fh:
        fh.write("".join(lines))
    return True


_C_BINOPS = {ast.Add: "+", ast.Sub: "-", ast.Mult: "*", ast.Div: "/", ast.FloorDiv: "/", ast.Mod: "%"}
_C_COMPARISONS = {ast.Eq: "==", ast.NotEq: "!=", ast.Lt: "<", ast.LtE: "<=", ast.Gt: ">", ast.GtE: ">="}
# C++ precedence, higher binds tighter: a sub-expression is bracketed only where it binds looser
_C_PREC = {"?:": 1, "||": 2, "&&": 3, "==": 4, "!=": 4, "<": 5, "<=": 5, ">": 5, ">=": 5, "+": 6, "-": 6,
           "*": 7, "/": 7, "%": 7, "!": 8}
_C_PRIMARY = 9


def _c_wrap(code, prec, need):
    """code bracketed when its precedence is below need."""
    return f"({code})" if prec < need else code


def soc_vec_size_bytes(op) -> Optional[int]:
    """The vector width in bytes shared by every SoC the operator supports (SOC_CONFIGS), or None
    when they differ or one is unknown: the node is built once for all of them."""
    widths = {SOC_CONFIGS.get(s, {}).get("vec_size_bytes") for s in op.supported_socs or SOC_CONFIGS}
    return widths.pop() if len(widths) == 1 and None not in widths else None


def c_size_expr(formula, op) -> Optional[str]:
    """A size formula of the master JSON as a C++ expression over the node's members, or None.

    The node sees its geometry in its buffer descriptors: input0's channel and sample
    axes are its width / height (by layout), dim0 / dim1 its height / width, dtype_size
    is sizeof(T), and a config scalar is _config.<name>. Names the node cannot
    see (soc_alignment, an array) give None. Brackets follow C++ precedence (each operand of
    && / || / ! bracketed, as MISRA asks); max / min (two or more values) and pow2_ceil
    call the node's size helpers (tisp_kernel_generator.SIZE_HELPERS).
    """
    if is_whole(formula):
        return f"{formula}U"
    if not isinstance(formula, str):
        return None
    try:
        tree = ast.parse(formula, mode="eval")
    except SyntaxError:
        return None
    var_in, var_out = variadic_sides(op)
    in_count = variadic_count_name(op, "inputs")
    out_count = variadic_count_name(op, "outputs")
    in0 = "_in[0]" if len(op.inputs) > 1 or var_in else "_in"
    out0 = "_out[0]" if len(op.outputs) > 1 or var_out else "_out"
    if not op.inputs:       # a source node has no _in: its geometry is output 0's
        in0 = out0
    anchor = op.inputs or op.outputs
    channels, samples = anchor[0].axis_names() if anchor else ("num_channels", "num_samples")
    names = {    # name -> (C++ code, precedence)
        channels: (f"({in0}.isInterleave == 1U) ? {in0}.width : {in0}.height", _C_PREC["?:"]),
        samples: (f"({in0}.isInterleave == 1U) ? {in0}.height : {in0}.width", _C_PREC["?:"]),
        "dim0": (f"{in0}.height", _C_PRIMARY), "dim1": (f"{in0}.width", _C_PRIMARY),
        "out_dim0": (f"{out0}.height", _C_PRIMARY), "out_dim1": (f"{out0}.width", _C_PRIMARY),
        "dtype_size": ("sizeof(T)", _C_PRIMARY), "out_dtype_size": ("sizeof(TOut)" if op.outputs and op.outputs[0].dtype_relation != "same"
                           else "sizeof(T)", _C_PRIMARY),     # output 1's element size
        "is_interleaved": (f"{in0}.isInterleave", _C_PRIMARY),
        in_count: ("_numInputs", _C_PRIMARY), out_count: ("_numOutputs", _C_PRIMARY),
    }
    vec_bytes = soc_vec_size_bytes(op)
    if vec_bytes:       # the SoC's vector width; float32/float64 read two vectors per fetch (resolve_ele_count)
        names["vec_size_bytes"] = (f"{vec_bytes}U", _C_PRIMARY)
        names["vec_ele_count"] = (f"({vec_bytes}U / sizeof(T)) * ((sizeof(T) >= 4U) ? 2U : 1U)", _C_PREC["*"])
    for n in per_stream_names(op):           # one extent per stream: no single C++ value
        names.pop(n, None)
    if not var_in:
        names.pop(in_count, None)
    if not var_out:
        names.pop(out_count, None)
    for q in op.build_time_params:
        if not q.array and not q.shape_only and q.name not in (in_count, out_count):
            names[q.name] = (f"static_cast<size_t>(_config.{q.name})", _C_PRIMARY)
    if out_typed_by_kind(op):     # each output's element size is that of its own type
        names.update({f"out{k}_dtype_size": (f"sizeof({out_sizeof_type(op, k)})", _C_PRIMARY)
                      for k in range(len(op.outputs))})
        names["out_dtype_size"] = names["out0_dtype_size"]
    out_channels, out_samples = output_only_axes(op)    # an axis only output 1 has (ifftr1dBatched's fft_size)
    if out_channels:
        names[out_channels] = (f"({out0}.isInterleave == 1U) ? {out0}.width : {out0}.height", _C_PREC["?:"])
    if out_samples:
        names[out_samples] = (f"({out0}.isInterleave == 1U) ? {out0}.height : {out0}.width", _C_PREC["?:"])
    for cv in op.codegen_values:        # a codegen parameter: its Config field (an own axis passed on)
        if cv.type != "bool" and not cv.array:
            names[cv.name] = (f"static_cast<size_t>(_config.{cv.name})", _C_PRIMARY)
            # One that passes a name on (numWeightRows = num_weight_rows) gives the node that name too
            if isinstance(cv.value, str) and IDENTIFIER.match(cv.value.strip()):
                names.setdefault(cv.value.strip(), names[cv.name])

    derived = op_derived(op)
    resolving = set()       # derived axes being translated (a cycle gives None)
    stream = None           # (name, sum helper key) of the variadic input's per-stream axis
    if var_in and op.inputs[0].stream_axis in STREAM_AXES:
        k = STREAM_AXES.index(op.inputs[0].stream_axis)
        stream = (op.inputs[0].axis_names()[k], ("sum_channels", "sum_samples")[k])

    def emit_derived(name):
        """A derived axis as C++ over what the node knows, or None (its own formula uses a name it cannot see).
        The axis name itself is never emitted: TVM-internal."""
        formula = derived.get(name)
        if name in resolving or formula is None:
            return None
        if is_whole(formula):
            return f"{formula}U", _C_PRIMARY
        try:
            tree = ast.parse(formula, mode="eval")
        except (SyntaxError, TypeError):
            return None
        resolving.add(name)
        try:
            return emit(tree.body)
        finally:
            resolving.discard(name)

    def emit(node):
        """(C++ code, precedence) of node, or None."""
        if isinstance(node, ast.Constant) and is_whole(node.value) and node.value >= 0:
            return f"{node.value}U", _C_PRIMARY
        if isinstance(node, ast.Name):
            return names[node.id] if node.id in names else emit_derived(node.id)
        if (stream and isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and node.func.id == "sum"
                and not node.keywords and len(node.args) == 1 and isinstance(node.args[0], ast.Name)
                and node.args[0].id == stream[0]):
            return f"{SIZE_HELPERS[stream[1]][0]}(_in, _numInputs)", _C_PRIMARY
        children = node.args if isinstance(node, ast.Call) else \
            [n for n in ast.iter_child_nodes(node) if isinstance(n, ast.expr)]
        parts = [emit(n) for n in children]
        if None in parts:
            return None
        if isinstance(node, ast.BinOp) and type(node.op) in _C_BINOPS:
            sym = _C_BINOPS[type(node.op)]
            (lc, lp), (rc, rp) = parts
            prec = _C_PREC[sym]       # left-associative: a right operand of the same precedence is bracketed
            return f"{_c_wrap(lc, lp, prec)} {sym} {_c_wrap(rc, rp, prec + 1)}", prec
        if isinstance(node, ast.Compare) and len(node.ops) == 1 and type(node.ops[0]) in _C_COMPARISONS:
            sym = _C_COMPARISONS[type(node.ops[0])]
            (lc, lp), (rc, rp) = parts
            prec = _C_PREC[sym]
            return f"{_c_wrap(lc, lp, prec + 1)} {sym} {_c_wrap(rc, rp, prec + 1)}", prec
        if isinstance(node, ast.BoolOp):
            sym = "&&" if isinstance(node.op, ast.And) else "||"
            return f" {sym} ".join(_c_wrap(c, p, _C_PRIMARY) for c, p in parts), _C_PREC[sym]
        if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
            (c, p), = parts
            return f"!{_c_wrap(c, p, _C_PRIMARY)}", _C_PREC["!"]
        if isinstance(node, ast.IfExp):        # iter_child_nodes order: test, body, orelse
            (cc, cp), (ac, ap), (bc, bp) = parts
            need = _C_PREC["?:"] + 1
            return f"({cc}) ? {_c_wrap(ac, ap, need)} : {_c_wrap(bc, bp, need)}", _C_PREC["?:"]
        if isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and not node.keywords:
            return _c_call(node.func.id, parts)
        return None

    expr = emit(tree.body)
    return None if expr is None else f"static_cast<size_t>({expr[0]})"


def _c_minmax(func):
    """max / min of two or more values: nested calls of the node's size helper."""
    def emit(args):
        if len(args) < 2:
            return None
        helper = SIZE_HELPERS[func][0]
        args = [_c_wrap(c, p, _C_PREC["?:"] + 1) for c, p in args]     # a conditional argument bracketed
        code = args[0]
        for c in args[1:]:
            code = f"{helper}({code}, {c})"
        return code, _C_PRIMARY
    return emit


def _c_pow2_ceil(args):
    return (f"{SIZE_HELPERS['pow2_ceil'][0]}({args[0][0]})", _C_PRIMARY) if len(args) == 1 else None


def _c_align_up(args):
    if len(args) != 2:
        return None
    (x, xp), (a, ap) = args
    a = _c_wrap(a, ap, _C_PRIMARY)
    return f"(({_c_wrap(x, xp, _C_PREC['+'])} + {a} - 1U) / {a}) * {a}", _C_PREC["*"]


def _c_sum(args):
    """sum() has a C++ form only over the variadic input's per-stream axis, which c_size_expr
    emits itself (sizeSumChannels / sizeSumSamples); any other sum has none."""
    return None


# The C++ form of each formula function (tisp.common.descriptor_eval.FORMULA_FUNCS, the one list; a test
# keeps the two in step): [(code, precedence)] of the arguments -> (code, precedence), or None (no C++
# form: the node then does not check that size). A new formula function adds its entry here.
C_FORMS = {"max": _c_minmax("max"), "min": _c_minmax("min"), "sum": _c_sum,
           "align_up": _c_align_up, "pow2_ceil": _c_pow2_ceil}


def _c_call(func, args):
    """(C++ code, precedence) of a formula function's call (C_FORMS); None when it has no C++ form."""
    form = C_FORMS.get(func)
    return form(args) if form else None


def _c_literal(value, ctype):
    """A default / bound as a C++ literal of the parameter's type."""
    if ctype == STRING_TYPE:            # text: an escaped C string literal, never evaluated
        return c_string_literal(value)
    if ctype == "bool":
        return "true" if value else "false"
    if ctype in ("float", "T"):
        return f"{float(value)!r}f"
    if is_template_type(ctype):        # T<k> / TOut<k>: the port's own type, converted from the float literal
        return f"static_cast<{ctype}>({float(value)!r}f)"
    if ctype == "double":
        return repr(float(value))
    if ctype == "uint64_t":
        return f"{int(value)}ULL"
    if ctype == "int64_t":
        return f"{int(value)}LL"
    if ctype in ("uint8_t", "uint16_t", "uint32_t", "size_t"):
        return f"{int(value)}U"
    return str(int(value))


# The range of each scalar type the node checks: a bound at the type's own limit can never fail,
# so the node skips it (a check against it would also trip -Wtype-limits).
TYPE_LIMITS = {t: r for t, r in INTEGER_RANGES.items()}


def _at_type_limit(value, ctype, end):
    """Whether a min (end 0) / max (end 1) is the type's own limit; a float's when it rounds to +-FLT_MAX."""
    if ctype == "double":
        return abs(value) >= 1.7976931348623157e308 and (value < 0) == (end == 0)
    if ctype in ("float", "T") or is_template_type(ctype):
        return abs(value) > FLT_MAX - FLT_HALF_ULP and (value < 0) == (end == 0)
    limit = TYPE_LIMITS.get(ctype, (None, None))[end]
    return limit is not None and value == limit


NO_C_COUNT = "uses a name the node cannot compute (no C++ element count)"


def own_size_rows(p, op):
    """For an array whose size has an axis derived from the array's own size (fir's num_coeff_channels =
    max(1, pCoeffs_size // filterSize)): {"axis", "row" (one row's element formula over the other axes),
    "allowed" (the axis's allowed values, [] when unlisted), "initial" (rows before any set)}; None otherwise."""
    derived = op_derived(op)
    axes = spec_model._array_axes(p)
    own = [a for a in axes if isinstance(derived.get(a), str) and re.search(rf"\b{p.name}_size\b", derived[a])]
    if len(own) != 1:
        return None
    others = [a for a in axes if a != own[0]]
    row = "1" if not others else spec_model.array_count(
        spec_model.Parameter(name=p.name, type=p.type, array=True, size=", ".join(str(a) for a in others)))
    allowed = [str(v) for v in spec_model.op_allowed(op).get(own[0], [])]
    literal = next((a for a in allowed if a.isdigit()), None)
    return {"axis": own[0], "row": row, "allowed": allowed, "initial": f"{int(literal)}U" if literal else "1U"}


def in_operator_catalog(op) -> bool:
    """Whether the SDK operator catalog already has op's descriptor (no new node C++ is generated for it)."""
    return (spec_model.OPERATORS_DIR / f"{op.name}.json").exists()


def kernel_spec(op: CustomOperator):
    """(spec, notes): the tisp_kernel_generator spec of op's node, and what it could not fill in.

    Config parameters are the node's Config, runtime parameters its
    TunableParams, listed arrays first as build() numbers their param_id, so the
    node's ParamId enum and the master JSON agree.
    """
    notes = []
    cataloged = in_operator_catalog(op)    # no C++ is generated for it: the size notes would be noise
    layouts = [l for l in LAYOUTS if l in op.supported_layouts]
    layout = layouts[0] if len(layouts) == 1 else "any"
    dtypes = op.inputs[dtype_plan(op)["primary"]].dtypes if op.inputs else ["float32"]
    code = op.code or Code()

    def param(p):
        q = {"name": p.name, "type": STRING_CPP if p.type == STRING_TYPE else p.type,
             "description": param_description(p)}
        if p.array:
            q["array"] = True
            rows = own_size_rows(p, op)
            count = c_size_expr(rows["row"] if rows else array_count(p), op)
            if rows and count is not None:
                allowed = [c_size_expr(a, op) for a in rows["allowed"]]
                if None in allowed:
                    count = None
                else:
                    q["rows"] = {"axis": rows["axis"], "allowed": allowed, "initial": rows["initial"]}
            if count is None:   # previewable, but generate() refuses to write a node that copies 0 elements
                if not cataloged:
                    notes.append(f"parameter '{p.name}': size '{p.size}' {NO_C_COUNT}; add a codegen Config parameter "
                                 "that carries the missing name (e.g. numRows = num_rows)")
                count = "0U"
            q["count"] = count
            return q
        # A template-typed scalar whose port only has whole-number dtypes (a dropdown / toggle) gets integer literals
        lit = (lambda v: str(int(v))) if is_whole_template(op, p) else (lambda v: _c_literal(v, p.type))
        q["default"] = lit(p.value)
        lo, hi = p.min, p.max
        if p.choices and p.type != "bool":   # the node accepts the choices only
            values = sorted((int(str(k).strip()), str(v).strip()) for k, v in p.choices.items())
            q["choices"] = [{"value": lit(v), "label": label} for v, label in values]
            lo, hi = values[0][0], values[-1][0]
        if lo is not None and not _at_type_limit(lo, p.type, 0):
            q["min"] = lit(lo)
        if hi is not None and not _at_type_limit(hi, p.type, 1):
            q["max"] = lit(hi)
        return q

    scratch = {"required": op.scratch is not None, "description": op.scratch_description.strip() or "Scratch buffer",
               "minBytes": ""}
    if op.scratch is not None:      # TVM sizes the scratch; a formula with no C++ form only drops the node's own check
        scratch["minBytes"] = c_size_expr(op.scratch, op) or ""

    runtime = [p for p in op.runtime_params if p.array] + [p for p in op.runtime_params if not p.array]
    tuning = [param(p) for p in runtime]
    if op.bypass:                       # ID 0, 0 or 1
        tuning.insert(0, param(bypass_param()))
    build_params = node_build_params(op)
    spec = {
        "information": {
            "component": op.name,
            "library": op.library,
            "uses": list(code.uses),
            "description": op.description,
            "supportedSocs": [d.lower() for d in op.supported_devices],
            "dataTypes": [NODE_TYPES[d] for d in dtypes if d in NODE_TYPES] or ["float"],
            # input template parameters beyond T (T1, ...): the data types of each template input
            **({"extraTypes": [{"name": f"T{k}", "dataTypes": [NODE_TYPES[d] for d in op.inputs[k].dtypes if d in NODE_TYPES]}
                               for k in template_inputs(op)[1:]]} if len(template_inputs(op)) > 1 else {}),
            **({"outDataTypes": [NODE_TYPES[d] for d in out_dtype_types(op, out_dtype) if d in NODE_TYPES],
                **({"dtypePairs": [[NODE_TYPES[i], NODE_TYPES[o]] for i, o in pairs]}
                   if (pairs := out_dtype_pairs(op, out_dtype)) else {})}
               if (out_dtype := out_typed_port(op)) else {}),
            # output template parameters beyond TOut (TOut1, ...): the data types of each template output
            **({"extraOutTypes": [{"name": f"TOut{k}", "dataTypes": [NODE_TYPES[d] for d in out_dtype_types(op, port) if d in NODE_TYPES]}
                                  for k, port in out_extra_templates(op)]} if out_extra_templates(op) else {}),
            **({"configTemplated": True} if config_templated(op) else {}),
            "guiGroup": op.gui.group,
            "guiShape": node_shape(op),
            "guiIcon": op.gui.icon_widget.strip() or default_icon(op),
        },
        "io": {
            "inputs": [{"layout": layout, "description": port.description.strip() or port.name,
                        # a later input with its own fixed dtype is checked as that C++ type, not as T
                        **({"type": NODE_TYPES[fx]} if (fx := fixed_port_dtype(op, port)) in NODE_TYPES
                           else {"type": tn} if (tn := input_type_name(op, k)) not in (None, "T") else {})}
                       for k, port in enumerate(op.inputs)],
            "outputs": [{"layout": layout, "description": port.description.strip() or port.name,
                         **({"type": out_sizeof_type(op, k)} if out_typed_by_kind(op)
                            else {"type": "TOut" if port.dtype_relation != "same" else "T"} if out_dtype else {})}
                        for k, port in enumerate(op.outputs)],
            "variadicInputs": any(p.variadic for p in op.inputs),
            "variadicOutputs": any(p.variadic for p in op.outputs),
            **({"inplace": True} if op.inplace else {}),
        },
        "memoryRequirements": {
            "states": [{"name": st.name, "description": st.description.strip() or f"{st.name} state",
                        **({} if st.clear_on_reset else {"clearOnReset": False})} for st in op.states],
            "scratch": scratch,
            "handle": {"required": has_handle(op)},      # the same rule as the master JSON's memory.uses_handle
        },
        "parameters": {
            "configuration": [param(p) for p in build_params] + [
                {"name": cv.name, "type": cv.type,
                 "default": _c_literal(cv.value if isinstance(cv.value, (bool, int, float)) else 0, cv.type),
                 "description": f"{cv.description.strip() or cv.name} (set by codegen)"}
                for cv in op.codegen_values],
            "tuning": tuning,
            **({"bypass": BYPASS_PARAM} if op.bypass else {}),
        },
        "code": {"constructor": code.construction_code, "exec": code.execute_code,
                 "includes": code.includes or "",
                 "applyParams": code.apply_params_code},
    }
    g = library_generation_of(op)
    if g is not None:
        host_lib_files = getattr(g, "host_lib_files", None) or {}
        spec["build"] = {
            "thirdPartyInclude": " ".join(p.strip() for p in (g.header_paths if isinstance(g.header_paths, list) else ([g.header_paths] if g.header_paths else [])) if p.strip()),
            "thirdPartyLibs": {d.lower(): norm_lib_list(g.lib_files.get(d)) for d in op.supported_devices
                               if norm_lib_list(g.lib_files.get(d))},
            "hostBuild": bool(g.host_build),
            "hostLibs": (
                {d.lower(): norm_lib_list(host_lib_files.get(d)) for d in op.supported_devices
                 if norm_lib_list(host_lib_files.get(d))}
                if host_lib_files and any(norm_lib_list(host_lib_files.get(d)) for d in op.supported_devices)
                else (g.host_lib if isinstance(g.host_lib, dict) else g.host_lib.strip())
            ),
        }
    return spec, notes


def render_node(spec, cf=None, tisp_root=None):
    """Render the node's files in memory (tisp_kernel_generator.render on a copy of spec)."""
    style = os.path.join(tisp_root or default_tisp_root(), "cmake", ".clang-format")
    return render(copy.deepcopy(spec), cf, style)


def main(argv=None):
    ap = argparse.ArgumentParser(description="Generate a TISP node (common node API) from a kernel spec.",
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--spec", help="JSON kernel spec (operator_generator.py writes <name>_kernel_spec.json)")
    g = ap.add_argument_group("information")
    g.add_argument("--component", help="node name, e.g. gainNCh or 'gain NCh' (files TISP_gainNCh.*, class GainNCh)")
    g.add_argument("--library", help=f"namespace / folder of the node: one of {', '.join(LIBRARY_INFO)}")
    g.add_argument("--description", help="one-line node description")
    g.add_argument("--socs", help="comma-separated supported SoCs, e.g. am62d,am275")
    g.add_argument("--uses", help="comma-separated libraries called in exec(), e.g. audiolib,dsplib")
    g.add_argument("--data-types", help="comma-separated element types to instantiate, e.g. float,double")
    g = ap.add_argument_group("inputs / outputs")
    g.add_argument("--input", action="append",
                   help="'interleaved:', 'planar:' or 'any:description' (repeat per input, in order)")
    g.add_argument("--output", action="append",
                   help="'interleaved:', 'planar:' or 'any:description' (repeat per output, in order)")
    g = ap.add_argument_group("memory requirements")
    g.add_argument("--state", action="append", help="'name:description' (repeat per state buffer)")
    g.add_argument("--scratch", help="scratch buffer description (makes scratch required)")
    g.add_argument("--scratch-min-bytes", help="C expression for the minimum scratch size in bytes")
    g = ap.add_argument_group("parameters")
    g.add_argument("--config", action="append", help="'type name [default [min [max]]]:description'")
    g.add_argument("--tuning", action="append", help="'type name [default [min [max]]]:description'")
    g.add_argument("--tuning-array", action="append",
                   help="'elemType name countExpr:description' (caller-owned array, e.g. 'T gains _in.width:...')")
    g = ap.add_argument_group("code")
    g.add_argument("--ctor-code", help="code inserted in the constructor after validation")
    g.add_argument("--ctor-code-file", help="file with code inserted in the constructor")
    g.add_argument("--exec-code", help="code inserted in exec()")
    g.add_argument("--exec-code-file", help="file with code inserted in exec()")
    g = ap.add_argument_group("output")
    g.add_argument("--out", default="generated", help="output directory when --tisp-root is not given")
    g.add_argument("--tisp-root", help="write into a tisp tree (includes/, src/<NS>/)")
    g.add_argument("--register", action="store_true", help="add the header to includes/tisp.hpp (needs --tisp-root)")
    g.add_argument("--force", action="store_true", help="overwrite existing files")
    g.add_argument("--clang-format", help="path to clang-format (auto-detected if omitted)")
    g.add_argument("--no-format", action="store_true", help="skip clang-format")
    g.add_argument("--dump-spec", action="store_true", help="print the merged spec as JSON and exit")
    args = ap.parse_args(argv)

    cf = None if args.no_format else find_clang_format(args.clang_format)
    try:
        spec = empty_spec()
        if args.spec:
            with open(args.spec, encoding="utf-8") as fh:
                merge(spec, json.load(fh))
        apply_cli(spec, args)
        if args.dump_spec:
            validate(spec)
            print(json.dumps(spec, indent=2))
            return 0
        if args.register and not args.tisp_root:
            raise SpecError("--register needs --tisp-root")

        style = os.path.join(args.tisp_root or default_tisp_root(), "cmake", ".clang-format")
        r = render(spec, cf, style)
        root = args.tisp_root or args.out
        overview_dir = args.out if args.tisp_root else root
        for path in write_rendered(r, root, overview_dir, detect_newline(args.tisp_root), args.force):
            print(f"generated {path}")
        if args.register:
            added = register_include(args.tisp_root, r["model"].comp, detect_newline(args.tisp_root))
            print(("registered in" if added else "already in") + " includes/tisp.hpp")
        print("clang-format applied" if r["formatted"] else
              "clang-format not found; run it with tisp/cmake/.clang-format")
        for w in r["warnings"]:
            print(f"note: {w}")
        return 0
    except (SpecError, OSError, json.JSONDecodeError, subprocess.CalledProcessError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
