"""
Dtype tables — the one place a Relay/numpy dtype name is mapped to anything.

Codegen, the RTOS test generator and the pyeval references all need a dtype's
C++ element type or its size; they read it from here so the tables cannot
drift apart. Free of TVM dependencies.
"""

import re


def template_input_index(desc: dict) -> int:
    """
    Index of the signal input that supplies the node's template type T.

    Parsed from codegen.template_from ('signal_inputs[1].dtype' -> 1); the
    first signal_inputs term wins. Descriptors without one use input 0.
    """
    tmpl_from = (desc.get("codegen") or {}).get("template_from") or ""
    m = re.search(r"signal_inputs\[(\d+)\]\.dtype", tmpl_from)
    return int(m.group(1)) if m else 0


def template_input_indices(desc: dict) -> list:
    """
    Indices of every signal input that supplies a C++ template type, in
    codegen.template_from order: the primary (see template_input_index) first,
    then the others in ascending index. Empty when template_from names no
    signal input (an output-only template).
    """
    tmpl_from = (desc.get("codegen") or {}).get("template_from") or ""
    found = []
    for m in re.finditer(r"signal_inputs\[(\d+)\]\.dtype", tmpl_from):
        k = int(m.group(1))
        if k not in found:
            found.append(k)
    if not found:
        return []
    return [found[0]] + sorted(k for k in found[1:])


def template_param_name(desc: dict, k: int) -> str:
    """C++ template parameter name of template input k: 'T' for the primary, else 'T<k>'."""
    return "T" if k == template_input_index(desc) else f"T{k}"


def input_dtype_sources(desc: dict) -> list:
    """
    Per signal input (port order), where its dtype comes from:
      ("template", None)  the port supplies a template type of its own
      ("shares", j)       it must receive the dtype of template input j
      ("fixed", None)     it takes its own single supported dtype

    A port with signal_inputs[k].dtype_from takes that input. Without it, a
    non-template port with several supported dtypes shares the first template
    input (template_from order) whose supported_dtypes set equals its own; none
    matching is a descriptor error. A single-dtype port is fixed. A descriptor
    whose template_from names no signal input has no template ports, so every
    port is checked against its own supported dtypes only.
    """
    ports = sorted(desc.get("signal_inputs") or [], key=lambda p: p["index"])
    tmpl = template_input_indices(desc)
    by_index = {p["index"]: p for p in ports}
    sources = []
    for port in ports:
        k = port["index"]
        dtypes = port.get("supported_dtypes") or []
        if k in tmpl:
            sources.append(("template", None))
            continue
        j = port.get("dtype_from")
        if j is not None:
            if j not in tmpl:
                raise ValueError(
                    f"Descriptor '{desc.get('name')}': signal_inputs[{k}].dtype_from = {j} "
                    f"is not a template input (template inputs: {tmpl}).")
            sources.append(("shares", j))
        elif not tmpl or len(dtypes) < 2:
            sources.append(("fixed", None))
        else:
            match = next((t for t in tmpl
                          if set(by_index[t].get("supported_dtypes") or []) == set(dtypes)), None)
            if match is None:
                raise ValueError(
                    f"Descriptor '{desc.get('name')}': signal_inputs[{k}] supports {dtypes}, "
                    f"which no template input supports; set signal_inputs[{k}].dtype_from "
                    f"or list one dtype.")
            sources.append(("shares", match))
    return sources


def shared_dtype_error(desc: dict, dtypes: list):
    """
    Message for the first port that receives a different dtype than the template
    input it shares, or None. `dtypes` holds one entry per signal input (None or
    missing entries are skipped).
    """
    for k, (kind, j) in enumerate(input_dtype_sources(desc)):
        if kind != "shares" or k >= len(dtypes) or j >= len(dtypes):
            continue
        if dtypes[k] is None or dtypes[j] is None or dtypes[k] == dtypes[j]:
            continue
        why = (f"both use template type {template_param_name(desc, j)}"
               if (desc["signal_inputs"][k].get("dtype_from") is None)
               else f"signal_inputs[{k}].dtype_from = {j}")
        return (f"'{desc.get('name')}': input {k} ({dtypes[k]}) must have the same dtype "
                f"as input {j} ({dtypes[j]}): {why}")
    return None


def port_dtypes_for(desc: dict, template_dtypes) -> list:
    """
    Dtype each signal input receives when every template input gets
    `template_dtypes` (one dtype for all, or {input index: dtype}): template
    ports and the ports sharing one take it (a sharer of an unlisted input takes
    the primary's), a fixed port its single supported dtype (see input_dtype_sources).
    """
    primary = template_input_index(desc)
    ports = sorted(desc["signal_inputs"], key=lambda p: p["index"])
    out = []
    for port, (kind, j) in zip(ports, input_dtype_sources(desc)):
        k = port["index"] if kind == "template" else j
        dt = (template_dtypes.get(k, template_dtypes.get(primary))
              if isinstance(template_dtypes, dict) else template_dtypes)
        if kind == "fixed":
            supported = port["supported_dtypes"]
            # a multi-dtype fixed port only exists without any template input: it takes the case dtype if it can
            dt = dt if len(supported) > 1 and dt in supported else supported[0]
        out.append(dt)
    return out


def template_output_indices(desc: dict) -> list:
    """
    Indices of every signal output that supplies a C++ template type, in
    codegen.template_from order (ascending index): the first is TOut, the rest
    TOut<k>. Empty when template_from names no signal output.
    """
    tmpl_from = (desc.get("codegen") or {}).get("template_from") or ""
    found = []
    for m in re.finditer(r"signal_outputs\[(\d+)\]\.dtype", tmpl_from):
        k = int(m.group(1))
        if k not in found:
            found.append(k)
    return sorted(found)


def template_output_param_name(desc: dict, k: int) -> str:
    """C++ template parameter name of templated output k: 'TOut' for the first, else 'TOut<k>'."""
    first = template_output_indices(desc)
    return "TOut" if first and k == first[0] else f"TOut{k}"


def output_dtype_sources(desc: dict) -> list:
    """
    Per signal output (port order), where its dtype comes from:
      ("template", None)  a templated output: its own dtype spec (relation / parameter / fixed / map)
      ("shares", j)       signal_outputs[k].dtype_from: the dtype of templated output j
      ("own", None)       any other output: its own dtype spec

    dtype_from may chain (output 2 from 1, 1 from 0): ("shares", j) always names the root, a templated
    output with no dtype_from of its own, so the sources resolve in any port order. A dtype_from naming
    a missing or non-templated output, or a cycle, is a descriptor error.
    """
    ports = sorted(desc.get("signal_outputs") or [], key=lambda p: p["index"])
    tmpl = template_output_indices(desc)
    name = desc.get("name")
    from_of = {p["index"]: p["dtype_from"] for p in ports if p.get("dtype_from") is not None}
    sources = []
    for port in ports:
        k = port["index"]
        if k not in from_of:
            sources.append(("template" if k in tmpl else "own", None))
            continue
        j, seen = from_of[k], [k]
        while j in from_of and j not in seen:
            seen.append(j)
            j = from_of[j]
        if j in seen and len(seen) > 1:
            raise ValueError(
                f"Descriptor '{name}': signal_outputs[{k}].dtype_from forms a cycle "
                f"({' -> '.join(str(i) for i in seen + [j])}).")
        if j == k or j not in tmpl:
            raise ValueError(
                f"Descriptor '{name}': signal_outputs[{k}].dtype_from = {from_of[k]} "
                f"is not a templated output (templated outputs: {tmpl}"
                + (f"; the chain ends at output {j}" if j != from_of[k] else "") + ").")
        sources.append(("shares", j))
    return sources


# Relay/numpy dtype -> (C++ element type, size in bytes); None: no C++ type
_DTYPES = {
    "float32": ("float",    4),
    "float64": ("double",   8),
    "float16": (None,       2),
    "int8":    ("int8_t",   1),
    "uint8":   ("uint8_t",  1),
    "int16":   ("int16_t",  2),
    "uint16":  ("uint16_t", 2),
    "int32":   ("int32_t",  4),
    "uint32":  ("uint32_t", 4),
    "int64":   ("int64_t",  8),
    "uint64":  ("uint64_t", 8),
    "bool":    ("bool",     1),
}

# dtypes a signal chain input/output and an operator's fixed output may carry
SIGNAL_DTYPES = (
    "int8", "uint8", "int16", "uint16", "int32", "uint32",
    "int64", "uint64", "float32", "float64",
)

# C/numpy spellings of a dtype -> the canonical Relay name ("float" is 32-bit, "int" 32-bit, as in C)
_DTYPE_ALIASES = {
    "float": "float32", "double": "float64", "half": "float16", "int": "int32",
    "unsigned": "uint32", "uint": "uint32", "short": "int16", "ushort": "uint16",
    "char": "int8", "uchar": "uint8", "long": "int64", "ulong": "uint64",
    "int8_t": "int8", "uint8_t": "uint8", "int16_t": "int16", "uint16_t": "uint16",
    "int32_t": "int32", "uint32_t": "uint32", "int64_t": "int64", "uint64_t": "uint64",
    "float_": "float32", "bool_": "bool", "boolean": "bool",
}


def canonical_dtype(dtype) -> str:
    """The canonical Relay/numpy name of a dtype spelling ("double" -> "float64", "int" -> "int32",
    "uint8_t" -> "uint8"); an unrecognised name is returned unchanged."""
    name = str(dtype).strip()
    return _DTYPE_ALIASES.get(name, name)


DTYPE_TO_CPP = {dtype: cpp for dtype, (cpp, _) in _DTYPES.items() if cpp is not None}

# Relay/numpy dtype -> TISP::Types enumerator (TISP_types.hpp), the dataType a
# TISP_BufDesc2D carries.
_TISP_TYPES = {
    "int8": "kInt8", "int16": "kInt16", "int32": "kInt32", "int64": "kInt64",
    "uint8": "kUint8", "uint16": "kUint16", "uint32": "kUint32", "uint64": "kUint64",
    "float16": "kFloat16", "float32": "kFloat32", "float64": "kFloat64",
}


def tisp_type(dtype) -> str:
    """TISP::Types enumerator of a dtype ("float32" -> "TISP::Types::kFloat32")."""
    name = _TISP_TYPES.get(str(dtype))
    if name is None:
        raise ValueError(f"dtype {dtype} has no TISP::Types enumerator")
    return f"TISP::Types::{name}"


def cpp_type(dtype, default=None) -> str:
    """
    C++ element type of a dtype ("float32" -> "float").

    An unknown dtype maps to `default`, or is returned unchanged when no
    default is given (so a name that already is a C++ type passes through).
    """
    dtype = str(dtype)
    return DTYPE_TO_CPP.get(dtype, dtype if default is None else default)


def get_dtype_size(dtype: str, default: int | None = None) -> int:
    """
    Size in bytes of one element of a dtype (bool: 1).

    An unknown dtype gives `default`, or raises ValueError when no default is given.
    """
    entry = _DTYPES.get(str(dtype))
    if entry is None:
        if default is not None:
            return default
        raise ValueError(f"Unsupported dtype: {dtype}")
    return entry[1]


def c_float_literal(value, dtype: str = "float32") -> str:
    """
    A C/C++ literal that holds exactly `value` as the dtype's type: a double for
    float64, else a float with the "f" suffix.

    Each is the shortest decimal that reads back to the same value, so a tiny
    coefficient keeps its precision (an 8-decimal "%.8f" wrote 3.2e-10 as 0).
    A non-finite value is the standard INFINITY / -INFINITY / NAN macro (<cmath>; not a
    compiler builtin, the board uses the TI C7x compiler), for either dtype.
    """
    import numpy as np

    if not np.isfinite(float(value)):
        v = float(value)
        return "NAN" if v != v else ("INFINITY" if v > 0 else "-INFINITY")

    if str(dtype) in ("float64", "double"):
        return repr(float(value))
    return str(np.float32(value)) + "f"      # str, not an f-string: that formats as a double


_C_ESCAPES = {"\\": "\\\\", '"': '\\"', "\n": "\\n", "\r": "\\r", "\t": "\\t"}


def c_string_literal(text) -> str:
    """
    text as a C++ string literal. Backslash, quote and the common whitespace
    escapes are written as such; any other control character becomes an octal
    escape, so a node name or a text parameter read from JSON cannot break the
    generated source.
    """
    out = []
    for ch in str(text):
        if ch in _C_ESCAPES:
            out.append(_C_ESCAPES[ch])
        elif ord(ch) < 0x20 or ord(ch) == 0x7F:
            out.append(f"\\{ord(ch):03o}")
        else:
            out.append(ch)
    return '"' + "".join(out) + '"'


def is_text_param(param: dict) -> bool:
    """A real text parameter (const char*): dtype "string" with no enum (an enum string is a selector)."""
    return param.get("dtype") == "string" and not param.get("enum")


def text_to_bytes(text):
    """A text parameter as the 1-D uint8 array (UTF-8 bytes + NUL) that carries it as a Relay constant."""
    import numpy as np
    text = str(text)
    if "\0" in text:
        raise ValueError(f"text parameter {text!r} contains an embedded NUL character, which a C string cannot carry")
    return np.frombuffer(text.encode("utf-8") + b"\0", dtype=np.uint8).copy()


def bytes_to_text(arr) -> str:
    """Inverse of text_to_bytes: the text a 1-D uint8 array carries."""
    import numpy as np
    text, _, rest = bytes(np.asarray(arr, dtype=np.uint8).tolist()).partition(b"\0")
    if rest.strip(b"\0"):
        raise ValueError("text bytes contain an embedded NUL followed by more data (it would be truncated)")
    return text.decode("utf-8")


def c_value_literal(value, dtype: str = "float32", selector: bool = False) -> str:
    """
    A C/C++ literal for one array element: a string as a quoted C literal (an enum `selector` is a bare
    token, written as is), float dtypes via c_float_literal,
    bool as true/false (str() would write the undeclared Python "True"),
    int64/uint64 with LL/ULL suffixes, else the plain integer.
    """
    canon = canonical_dtype(dtype)
    if canon == "string":
        return str(value) if selector else c_string_literal(value)
    if canon == "bool" or isinstance(value, bool) or type(value).__name__ == "bool_":
        return "true" if bool(value) else "false"
    if "float" in canon or canon == "double":
        return c_float_literal(value, canon)
    ival = int(value)
    if canon == "uint64":
        return f"{ival}ULL"
    if canon == "int64":
        if ival == -(1 << 63):
            return "(-9223372036854775807LL - 1)"
        return f"{ival}LL"
    return str(ival)


def _parameter_output_dtype(dtype_spec, specifier, in_dtype, lookup, default) -> str:
    """Output dtype for mode "parameter" (see resolve_output_dtype)."""
    value = lookup(specifier) if lookup else None
    if value:
        return str(value)
    # Unset: the kernel's default output for this input dtype is what the
    # descriptor's unspecified_dtype declares.
    fallback = dtype_spec.get("unspecified_dtype")
    if isinstance(fallback, dict) and in_dtype in fallback:
        return str(fallback[in_dtype])
    declared = default(specifier) if default else None
    return str(declared) if declared is not None else in_dtype


def resolve_output_dtype(dtype_spec, in_dtype, op_name, lookup=None, default=None, in_dtypes=None) -> str:
    """
    Output dtype of an operator port from its descriptor signal_outputs[i].dtype.

    Modes: "relation" (specifier "same": the template input's dtype, or with
    an "index" that of signal input `index`, read from `in_dtypes` (one dtype
    per input; without it the template dtype stands in)), "parameter" (the
    value of the named parameter, else unspecified_dtype[in_dtype], else the
    parameter's default, else the input dtype; checked against
    allowed_dtypes[in_dtype] when given), "fixed" (specifier is one of
    SIGNAL_DTYPES) and "map" (dtype_map[in_dtype]; an unlisted input dtype
    is rejected). A plain string is a legacy alias for fixed; no spec
    follows the input. `lookup(name)` returns the parameter's value or None;
    `default(name)` its declared default or None.
    """
    if dtype_spec is None:
        return in_dtype
    if isinstance(dtype_spec, str):
        dtype_spec = {"mode": "fixed", "specifier": dtype_spec}
    if not isinstance(dtype_spec, dict):
        raise ValueError(f"Invalid dtype specification {dtype_spec!r} in operator '{op_name}'.")
    mode = dtype_spec.get("mode")
    specifier = dtype_spec.get("specifier")
    if mode == "relation":
        if specifier != "same":
            raise ValueError(f"Invalid specifier '{specifier}' for mode 'relation' in operator '{op_name}'. Expected 'same'.")
        index = dtype_spec.get("index")
        if index is None:
            return in_dtype
        if in_dtypes is None:
            return in_dtype
        if not isinstance(index, int) or isinstance(index, bool) or not 0 <= index < len(in_dtypes) or in_dtypes[index] is None:
            raise ValueError(f"Operator '{op_name}': dtype relation index {index!r} names no input "
                             f"(inputs: {len(in_dtypes)}).")
        return in_dtypes[index]
    if mode == "fixed":
        if specifier not in SIGNAL_DTYPES:
            raise ValueError(
                f"Invalid specifier '{specifier}' for mode 'fixed' in operator '{op_name}'. "
                f"Expected one of {list(SIGNAL_DTYPES)}.")
        return specifier
    if mode == "map":
        out = (dtype_spec.get("dtype_map") or {}).get(in_dtype)
        if out is None:
            raise ValueError(
                f"Operator '{op_name}' does not support input dtype '{in_dtype}'. "
                f"Supported: {sorted(dtype_spec.get('dtype_map') or {})}.")
        return str(out)
    if mode == "parameter":
        out = _parameter_output_dtype(dtype_spec, specifier, in_dtype, lookup, default)
        allowed = dtype_spec.get("allowed_dtypes")
        if isinstance(allowed, dict) and out not in allowed.get(in_dtype, ()):
            raise ValueError(
                f"Operator '{op_name}' does not support {in_dtype} -> {out}. "
                f"Supported outputs for {in_dtype}: {list(allowed.get(in_dtype, []))}.")
        return out
    raise ValueError(f"Invalid dtype mode '{mode}' in operator '{op_name}'. Mode must be 'relation', 'parameter', 'fixed' or 'map'.")


def output_port_dtypes(desc: dict, in_dtype, op_name=None, lookup=None, default=None, in_dtypes=None) -> list:
    """
    Dtype of every signal output (port order) for a node whose template input has
    `in_dtype`: each port resolves its own dtype spec (resolve_output_dtype), and
    an output with dtype_from takes that templated output's dtype. `in_dtypes` (one
    dtype per signal input) serves relation specs with an "index"; without it every
    input is derived from `in_dtype` (port_dtypes_for).
    """
    sig_outs = desc.get("signal_outputs") or []
    if not sig_outs:            # a sink: no output ports
        return []
    name = op_name or desc.get("name")
    if in_dtypes is None and in_dtype is not None and desc.get("signal_inputs") and any(
            isinstance(o.get("dtype"), dict) and o["dtype"].get("index") is not None
            and o["dtype"].get("mode") == "relation" for o in sig_outs):
        in_dtypes = port_dtypes_for(desc, in_dtype)
    dtypes = [resolve_output_dtype(out.get("dtype"), in_dtype, name, lookup, default, in_dtypes)
              for out in sig_outs]
    if len(sig_outs) > 1:
        for k, (kind, j) in enumerate(output_dtype_sources(desc)):
            if kind == "shares":
                dtypes[k] = dtypes[j]
    return dtypes


# Scalar dtypes a scalar parameter (construction constant / config param) may resolve to.
SCALAR_PARAM_DTYPES = ("float32", "float64", "bool", "int8", "uint8", "int16", "uint16",
                       "int32", "uint32", "int64", "uint64", "string")


def is_mapped_param_dtype(param) -> bool:
    """True when a scalar param's dtype is the templated object form (mode "map")."""
    return isinstance(param.get("dtype"), dict)


def param_dtype_key(value) -> str:
    """A parameter value as a dtype_map key: int or integral float -> str(int(v)), bool -> "0"/"1", else str."""
    if hasattr(value, "item") and not isinstance(value, (str, bytes)):
        value = value.item()
    if isinstance(value, bool):
        return "1" if value else "0"
    if isinstance(value, int):
        return str(value)
    if isinstance(value, float) and value == int(value):
        return str(int(value))
    return str(value)


def _param_label(param) -> str:
    return str(param.get("parameter_name") or param.get("name"))


def resolve_output_dtypes(desc: dict, in_dtype=None, lookup=None, default=None, in_dtypes=None) -> list:
    """Resolved dtype of every signal output (port order; [] when there is none) for a node whose
    template input has `in_dtype`: the keys an "output_dtype" param dtype map picks from."""
    if not (desc.get("signal_outputs") or []):
        return []
    return output_port_dtypes(desc, in_dtype, desc.get("name"), lookup, default, in_dtypes)


def _pick_dtype(value, index):
    """`value` (one dtype, or a list of them, one per port) at port `index`; None when absent."""
    if value is None or isinstance(value, str):
        return value if index in (None, 0) else None
    return value[index] if 0 <= index < len(value) else None


def resolve_param_dtype(param, op_name, in_dtype=None, lookup=None, default=None, out_dtype=None,
                        in_dtypes=None) -> str:
    """
    Dtype of a scalar parameter (construction_constants / config_params entry).

    A string dtype is returned unchanged, except a port reference "signal_inputs[k].dtype" /
    "signal_outputs[k].dtype", which resolves to the dtype of that port (in_dtypes[k] / out_dtype[k]).
    The object form {"mode": "map",
    "specifier": ..., "dtype_map": {...}} is resolved from
      - specifier "input_dtype": dtype_map[in_dtype] (the template input's dtype), or with
        "index" k dtype_map[in_dtypes[k]] (the dtype of input k; `in_dtypes` holds one per input), or
      - specifier "output_dtype": dtype_map[the resolved dtype of output "index" (default 0)];
        `out_dtype` is that dtype, or the list of every output's dtype, or
      - specifier <parameter_name>: dtype_map[key of that parameter's value] where
        `lookup(name)` returns the value (None when not set) and `default(name)` the
        declared default.
    An unlisted key is a ValueError naming the op, the param and the key.
    """
    spec = param.get("dtype")
    label = _param_label(param)
    ref = port_dtype_ref(spec)
    if ref is not None:
        side, k = ref
        if side == "inputs":
            dtypes = _as_dtype_list(in_dtypes)
            if not dtypes and in_dtype is not None and k == 0:
                dtypes = [in_dtype]
        else:
            dtypes = _as_dtype_list(out_dtype)
        if k >= len(dtypes) or not dtypes[k]:
            raise ValueError(f"Operator '{op_name}': parameter '{label}' takes its dtype from "
                             f"{spec}, which is not known here.")
        return str(dtypes[k])
    if isinstance(spec, str) or spec is None:
        return spec
    if not isinstance(spec, dict) or spec.get("mode") != "map":
        raise ValueError(f"Operator '{op_name}': parameter '{label}' has invalid dtype {spec!r}.")
    specifier = spec.get("specifier")
    dtype_map = spec.get("dtype_map") or {}
    index = spec.get("index")
    if specifier == "input_dtype":
        got = in_dtype if index is None else _pick_dtype(in_dtypes, index)
        if got is None:
            raise ValueError(f"Operator '{op_name}': parameter '{label}' maps its dtype from "
                             f"input {'dtype' if index is None else index}, which is not known here.")
        key, what = str(got), "input dtype" if index is None else f"dtype of input {index}"
    elif specifier == "output_dtype":
        got = _pick_dtype(out_dtype, index or 0)
        if got is None:
            raise ValueError(f"Operator '{op_name}': parameter '{label}' maps its dtype from "
                             f"output {index or 0}, which is not known here.")
        key, what = str(got), f"dtype of output {index or 0}"
    else:
        value = lookup(specifier) if lookup else None
        if value is None and default:
            value = default(specifier)
        if value is None:
            raise ValueError(f"Operator '{op_name}': parameter '{label}' maps its dtype from "
                             f"parameter '{specifier}', which has no value and no default.")
        key, what = param_dtype_key(value), f"value of '{specifier}'"
    out = dtype_map.get(key)
    if out is None:
        raise ValueError(f"Operator '{op_name}': parameter '{label}' has no dtype for {what} "
                         f"'{key}'. Listed: {sorted(dtype_map)}.")
    return str(out)


def validate_embedded_dtype_maps(desc: dict) -> None:
    """
    Check every templated embedded-param dtype: mode "map", a tensor dtype for each value, and a specifier
    that is another scalar param with a fixed (string) dtype (a delay array that is uint32 samples or float32
    ms by delayUnit). A port-dtype specifier is not supported here. Raises ValueError.
    """
    params = desc.get("parameters") or {}
    scalars = {p.get("parameter_name"): p for p in list(params.get("construction_constants") or [])
               + list(params.get("config_params") or [])}
    for p in params.get("embedded_params") or []:
        spec = p.get("dtype")
        if not isinstance(spec, dict):
            continue
        label = _param_label(p)
        where = f"Operator '{desc.get('name')}': embedded parameter '{label}'"
        if spec.get("mode") != "map" or not spec.get("dtype_map"):
            raise ValueError(f"{where} dtype must be a map with a non-empty dtype_map.")
        if "index" in spec:
            raise ValueError(f"{where} dtype map takes no index.")
        other = scalars.get(spec.get("specifier"))
        if other is None or not isinstance(other.get("dtype"), str):
            raise ValueError(f"{where} maps its dtype from '{spec.get('specifier')}', which is not a scalar "
                             f"parameter with a fixed dtype.")


def param_dtype_candidates(param) -> list:
    """Every dtype a scalar param may take (for tools that know no input dtype or values)."""
    spec = param.get("dtype")
    if isinstance(spec, dict):
        out = []
        for v in (spec.get("dtype_map") or {}).values():
            if v not in out:
                out.append(str(v))
        return out
    if port_dtype_ref(spec):      # a port's dtype: any numeric one; an integer value is valid for all
        return ["int32"]
    return [spec] if spec else []


def param_generation_dtype(param) -> str:
    """One dtype to generate values for when the node's context is unknown: an integer
    candidate when any exists (integer values are valid for a float param too), else the first."""
    cands = param_dtype_candidates(param)
    for c in cands:
        if c.startswith(("int", "uint")):
            return c
    return cands[0] if cands else "float32"


def validate_text_params(desc: dict) -> None:
    """A text parameter (dtype "string", no enum) is build-time only: a construction_constant whose ctor_field
    struct is "build" (the Config struct) and that is not tunable. Raises ValueError. Enum selectors are exempt."""
    params = desc.get("parameters") or {}
    for section in ("config_params", "embedded_params", "codegen_params"):
        for p in params.get(section) or []:
            if is_text_param(p):
                raise ValueError(f"'{desc.get('name')}': text parameter '{p.get('parameter_name')}' must be a "
                                 f"construction_constant with ctor_field.struct 'build' (found in {section})")
    for p in params.get("construction_constants") or []:
        if is_text_param(p):
            struct = (p.get("ctor_field") or {}).get("struct")
            if struct != "build" or (p.get("tunable") or {}).get("enabled"):
                raise ValueError(f"'{desc.get('name')}': text parameter '{p.get('parameter_name')}' is build-time "
                                 f"only: ctor_field.struct must be 'build' and it cannot be tunable "
                                 f"(found struct {struct!r})")


def validate_param_dtype_maps(desc: dict) -> None:
    """
    Check every templated scalar param dtype of a descriptor: mode "map", scalar
    dtype values, and a specifier that is "input_dtype" / "output_dtype" (with an
    optional integer "index" naming the port, in range; 0 only beside a variadic port; an
    "output_dtype" needs an output, and no output may take its dtype from a parameter whose
    own dtype is mapped from "output_dtype", which would be circular) or another scalar param
    with a fixed (string) dtype. Raises ValueError.
    """
    validate_embedded_dtype_maps(desc)
    params = desc.get("parameters") or {}
    scalars = list(params.get("construction_constants") or []) + list(params.get("config_params") or [])
    by_name = {p.get("parameter_name"): p for p in scalars}
    name = desc.get("name")
    for p in scalars:
        spec = p.get("dtype")
        if not isinstance(spec, dict):
            continue
        label = _param_label(p)
        if spec.get("mode") != "map":
            raise ValueError(f"Operator '{name}': parameter '{label}' dtype mode must be 'map'.")
        for k, v in (spec.get("dtype_map") or {}).items():
            if v not in SCALAR_PARAM_DTYPES:
                raise ValueError(f"Operator '{name}': parameter '{label}' dtype_map[{k!r}] = {v!r} "
                                 f"is not a scalar dtype {list(SCALAR_PARAM_DTYPES)}.")
        if not spec.get("dtype_map"):
            raise ValueError(f"Operator '{name}': parameter '{label}' has an empty dtype_map.")
        spec_name = spec.get("specifier")
        index = spec.get("index")
        if index is not None:
            if spec_name not in ("input_dtype", "output_dtype"):
                raise ValueError(f"Operator '{name}': parameter '{label}' has an index, which only the "
                                 f"specifiers 'input_dtype' and 'output_dtype' take (not '{spec_name}').")
            if isinstance(index, bool) or not isinstance(index, int) or index < 0:
                raise ValueError(f"Operator '{name}': parameter '{label}' index must be an integer >= 0.")
        if spec_name in ("input_dtype", "output_dtype"):
            side = "input" if spec_name == "input_dtype" else "output"
            ports = sorted(desc.get(f"signal_{side}s") or [], key=lambda o: o["index"])
            if side == "output" and not ports:
                raise ValueError(f"Operator '{name}': parameter '{label}' maps its dtype from the "
                                 f"output dtype, but the operator has no signal output.")
            if index is not None:
                if index >= len(ports):
                    raise ValueError(
                        f"Operator '{name}': parameter '{label}' index {index} is out of range: the operator "
                        f"has {len(ports)} signal {side}(s).")
                if index != 0 and any((q.get("shape_spec") or {}).get("is_variadic") for q in ports):
                    raise ValueError(
                        f"Operator '{name}': parameter '{label}' index {index}: an operator with a variadic "
                        f"{side} port allows index 0 only (the first stream).")
        if spec_name == "output_dtype":
            for out_port in sorted(desc.get("signal_outputs") or [], key=lambda o: o["index"]):
                out_spec = out_port.get("dtype")
                if isinstance(out_spec, dict) and out_spec.get("mode") == "parameter":
                    src = by_name.get(out_spec.get("specifier"))
                    if src is not None and isinstance(src.get("dtype"), dict) \
                            and src["dtype"].get("specifier") == "output_dtype":
                        raise ValueError(
                            f"Operator '{name}': parameter '{label}' maps its dtype from the output dtype, "
                            f"but output {out_port['index']} takes its dtype from parameter "
                            f"'{out_spec.get('specifier')}' whose own dtype is mapped from the output dtype (circular).")
        if spec_name in ("input_dtype", "output_dtype"):
            continue
        other = by_name.get(spec_name)
        if other is None:
            raise ValueError(f"Operator '{name}': parameter '{label}' maps its dtype from "
                             f"'{spec_name}', which is not a scalar parameter of the operator.")
        if not isinstance(other.get("dtype"), str):
            raise ValueError(f"Operator '{name}': parameter '{label}' maps its dtype from "
                             f"'{spec_name}', whose own dtype is mapped (no chains of mappings).")


def validate_output_dtype_index(desc: dict) -> None:
    """Reject a signal output's relation dtype whose "index" (the input whose dtype it has) is not an
    integer >= 0, is out of range (so any index on an operator with no signal input), is used with a
    mode other than relation, or on an operator with a variadic input port (index 0 only). Raises ValueError."""
    name = desc.get("name")
    ins = sorted(desc.get("signal_inputs") or [], key=lambda o: o["index"])
    for out in desc.get("signal_outputs") or []:
        spec = out.get("dtype")
        if not isinstance(spec, dict) or "index" not in spec:
            continue
        index, where = spec["index"], f"Operator '{name}': signal_outputs[{out.get('index')}].dtype"
        if spec.get("mode") != "relation":
            raise ValueError(f"{where} has an index, which only mode 'relation' takes (not '{spec.get('mode')}').")
        if isinstance(index, bool) or not isinstance(index, int) or index < 0:
            raise ValueError(f"{where} index must be an integer >= 0.")
        if index >= len(ins):
            raise ValueError(f"{where} index {index} is out of range: the operator has {len(ins)} signal input(s).")
        if index != 0 and any((q.get("shape_spec") or {}).get("is_variadic") for q in ins):
            raise ValueError(f"{where} index {index}: an operator with a variadic input port allows index 0 only.")


# An embedded param's dtype may name a port: "signal_inputs[k].dtype" / "signal_outputs[k].dtype"
_PORT_DTYPE_RE = re.compile(r"signal_(inputs|outputs)\[(\d+)\]\.dtype")


def port_dtype_ref(spec):
    """("inputs"|"outputs", k) when `spec` is a port dtype reference, else None."""
    m = _PORT_DTYPE_RE.fullmatch(spec) if isinstance(spec, str) else None
    return (m.group(1), int(m.group(2))) if m else None


def dtype_is_templated(spec) -> bool:
    """True when a scalar param's dtype is not a fixed dtype: a map object or a port reference."""
    return isinstance(spec, dict) or port_dtype_ref(spec) is not None


def dtype_reads_outputs(spec) -> bool:
    """True when a scalar param's dtype needs the output dtypes: map on output_dtype or "signal_outputs[k].dtype"."""
    ref = port_dtype_ref(spec)
    if ref is not None:
        return ref[0] == "outputs"
    return isinstance(spec, dict) and spec.get("specifier") == "output_dtype"


def _as_dtype_list(value) -> list:
    if value is None:
        return []
    return [value] if isinstance(value, str) else list(value)


def resolve_embedded_dtype(spec, in_dtypes=None, out_dtypes=None, default: str = "float32") -> str:
    """
    Concrete dtype of an embedded param declared `spec`: the spec itself when it
    is a fixed dtype, else the dtype port k actually receives (in_dtypes[k], a
    signal input) or produces (out_dtypes[k]); `default` when that is not known.
    A single dtype string stands for a one-entry list.
    """
    ref = port_dtype_ref(spec)
    if ref is None:
        return spec
    side, k = ref
    dtypes = _as_dtype_list(in_dtypes if side == "inputs" else out_dtypes)
    return dtypes[k] if k < len(dtypes) and dtypes[k] else default


def embedded_port_cpp_name(desc: dict, spec):
    """
    C++ type name of an embedded param declared as a port dtype reference: the
    port's template parameter (T, T<k>, TOut, TOut<k>) when it is templated or
    shares one (dtype_from / same-set rule), else the fixed C++ type of a port
    with a single dtype. None when `spec` is no port reference or the port has no
    single C++ type.
    """
    ref = port_dtype_ref(spec)
    if ref is None:
        return None
    side, k = ref
    if side == "inputs":
        ports = sorted(desc.get("signal_inputs") or [], key=lambda p: p["index"])
        for port, (kind, j) in zip(ports, input_dtype_sources(desc)):
            if port["index"] != k:
                continue
            if kind == "template":
                return template_param_name(desc, k)
            if kind == "shares":
                return template_param_name(desc, j)
            dtypes = port.get("supported_dtypes") or []
            return DTYPE_TO_CPP.get(dtypes[0]) if len(dtypes) == 1 else None
        return None
    ports = sorted(desc.get("signal_outputs") or [], key=lambda p: p["index"])
    for port, (kind, j) in zip(ports, output_dtype_sources(desc)):
        if port["index"] != k:
            continue
        if kind == "template":
            return template_output_param_name(desc, k)
        if kind == "shares":
            return template_output_param_name(desc, j)
        spec_out = port.get("dtype")
        if isinstance(spec_out, dict) and spec_out.get("mode") == "fixed":
            return DTYPE_TO_CPP.get(spec_out.get("specifier"))
        return DTYPE_TO_CPP.get(spec_out) if isinstance(spec_out, str) else None
    return None
