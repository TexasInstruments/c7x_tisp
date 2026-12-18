#!/usr/bin/env python3
"""Operator generator: an Operator Spec -> master JSON + kernel spec + TISP node (hpp, cpp, makefile, overview).

The single entry point for the internal operator tool and for Signal Studio. The library of the spec decides the
rules (LIBRARY_FEATURES, LIBRARY_RULES); see jsons/docs/shared_operator_generator_design.md.

    python tools/tisp_registrator/generators/operator_generator.py --spec SPEC.json|- [--master-json-out DIR]
        [--tisp-out DIR]

Prints the JSON result on stdout (unformatted, LF). Writes nothing without an *-out option: --master-json-out DIR
gives DIR/<name>.json, --tisp-out DIR the node files (custom library: flat; else includes/ and src/<NS>/).
Exit 0: ok. 1: the Operator Spec has problems. 2: usage or file error.
Python: generate(spec, ...) -> dict; check(spec); write(result, master_json_dir, tisp_dir, library).
"""

import argparse
import json
import pathlib
import sys

if not __package__:     # run as a script: put the repo root on sys.path so tools.tisp_registrator.generators.* imports (PEP 366)
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[3]))
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
    __package__ = "tools.tisp_registrator.generators"
    __import__(__package__)

from .kernel_generator import tisp_kernel_generator as kgen
from spec.vocabulary import DEFAULT_LIBRARY_RULES, LIBRARIES, LIBRARY_RULES, library_rule
from .kernel_generator.master_json_generator import build, intake_from_master, pending_schema_items
from spec.model import check_problems, CUSTOM_LIBRARY, CustomOperator, from_dict, IntakeError, upgrade_intake, warning_problems
from .kernel_generator.tisp_kernel_generator import kernel_spec, NO_C_COUNT, render_node

# Passed through for the front end (tisp_wrapper_registration_tool.py), which imports this module only
from spec.vocabulary import CODE_LIBRARIES, LIBRARY_GUI_GROUPS, vocabulary  # noqa
from spec.model import DEFAULT_AXES  # noqa: F401,E402
from .kernel_generator.master_json_generator import import_problems  # noqa: F401,E402
from spec.model import (  # noqa: F401,E402
    DEFAULT_OUTPUT_DIR, HTML_DIR, form_derived, form_state, GUI_GROUP_MAX, GUI_GROUPS, INTAKE_DIR, LIBRARY_INFO, load_intake, OPERATORS_DIR, REPO_ROOT,
    tisp_class_full, tisp_names, TOOL_DIR, value_functions, value_generators,
)
from .kernel_generator.tisp_kernel_generator import (  # noqa: F401,E402
    default_tisp_root, detect_newline, find_clang_format, register_include, SpecError, write_rendered, write_text,
)

USAGE_ERROR, SPEC_PROBLEMS, OK = 2, 1, 0

TOOL_LABEL = "Internal Operator Tool"

# What the form offers; a library switches features off below (LIBRARY_FEATURES) and the checks follow
# (LIBRARY_RULES, check_problems' custom-library branch). The form gates its controls by these names only.
BASE_FEATURES = {"library_choice": True, "category_choice": True, "testing_section": True, "sdk_cases": True,
                 "pyeval": True, "icon_upload": True, "sdk_install": True, "repo_target": True,
                 "third_party_libs": True, "handle_choice": True, "multi_port": True, "circular_state": True,
                 "state_keep_values": True, "shape_helpers": True, "uses_fft": True}

# The Operator Spec fields behind each form feature that a library may switch off
# (the testing blocks, SDK cases and pyeval of a custom library are refused by check_problems itself)
FEATURE_FIELDS = {"icon_upload": ("gui.icon_file",), "uses_fft": ("uses_fft",)}

# What a library switches off or on (a library not listed keeps the base features, except those in
# DEFAULT_LIBRARY_FEATURES). A library that fixes the category (spec/vocabulary.LIBRARY_GUI_GROUPS) has no
# "category_choice". Only a custom library node is built by its own makefile (third_party_libs) and installed as a
# module of a DSPZeno SDK's custom_modules/ (sdk_install), and only there: its repo_target is off.
# Its spec chooses whether the node has a kernel handle (handle_choice); an SDK library node always has one.
# (the per-library rules table is spec/vocabulary.LIBRARY_RULES; these names stay for the front end)
DEFAULT_LIBRARY_FEATURES = DEFAULT_LIBRARY_RULES["features"]
LIBRARY_FEATURES = {lib: r["features"] for lib, r in LIBRARY_RULES.items()}


def form_features() -> dict:
    """Feature name -> whether the form offers it before a library is chosen."""
    return dict(BASE_FEATURES)


def features_for(library) -> dict:
    """The form features when the operator's library is library: the base features, narrowed by the library."""
    override = LIBRARY_FEATURES.get(library, DEFAULT_LIBRARY_FEATURES)
    return {name: on and override.get(name, True) for name, on in BASE_FEATURES.items()}


def _spec_value(op, path):
    value = op
    for part in path.split("."):
        value = getattr(value, part, None)
    return value


def _library_problems(op):
    if op.library in LIBRARIES:
        return []
    return [(f"Library must be {' or '.join(LIBRARIES)} for the {TOOL_LABEL} (got '{op.library}')", "library")]


def _id_problems(op):
    window = library_rule(op.library, "id_window")
    if window is None or not isinstance(op.id, int) or isinstance(op.id, bool):
        return []
    low, high = window
    if low <= op.id <= high:
        return []
    return [(f"ID must be a multiple of 100 from {low} to {high} for a {op.library} library operator (got {op.id})", "id")]


def _gated_field_problems(op):
    features = features_for(op.library)
    out = []
    for feature, paths in FEATURE_FIELDS.items():
        if features[feature]:
            continue
        for path in paths:
            if _spec_value(op, path) not in (None, "", {}, [], False):
                out.append((f"{path} is not available for a {op.library} library operator", path))
    return out


def library_problems(op) -> list:
    """The rules of op's library on op as (message, Operator Spec field), the same shape as check_problems."""
    out = []
    for rule in (_library_problems, _id_problems, _gated_field_problems):
        out += rule(op)
    return out


def all_problems(op) -> list:
    """check_problems plus the library's, without repeating a message."""
    problems = list(check_problems(op))
    seen = {msg for msg, _ in problems}
    return problems + [p for p in library_problems(op) if p[0] not in seen]


def load_operator(spec):
    """(CustomOperator, []) for an Operator Spec dict, or (None, [problem, ...]) when it cannot be read."""
    if not isinstance(spec, dict):
        return None, [{"msg": "the Operator Spec must be a JSON object", "field": None}]
    try:
        return from_dict(CustomOperator, upgrade_intake(spec), "intake"), []
    except IntakeError as e:
        return None, [{"msg": m, "field": None} for m in e.errors]


def _problem_dicts(pairs):
    return [{"msg": m, "field": f} for m, f in pairs]


def _result(**extra):
    return {"ok": False, "errors": [], "problems": [], "warnings": [], "pending": [], "notes": [],
            "master_json": None, "kernel_spec": None, "files": [], **extra}


def _check_op(op):
    """The result of reading and checking op: warnings and problems; ok stays False when there are problems."""
    result = _result()
    result["warnings"] = _problem_dicts(warning_problems(op))
    result["problems"] = _problem_dicts(all_problems(op))
    result["errors"] = [p["msg"] for p in result["problems"]]
    return result


def _checked(spec):
    """(op, result) for an Operator Spec dict; op is None when the spec cannot be read at all."""
    op, problems = load_operator(spec)
    if op is None:
        return None, _result(problems=problems, errors=[p["msg"] for p in problems])
    return op, _check_op(op)


def check(spec) -> dict:
    """Validate an Operator Spec: {ok, errors, problems, warnings}."""
    _, result = _checked(spec)
    result["ok"] = not result["problems"]
    return {k: result[k] for k in ("ok", "errors", "problems", "warnings")}


def _convert_newline(text, newline):
    if newline is None:
        return text
    return text.replace("\r\n", "\n").replace("\n", {"lf": "\n", "crlf": "\r\n"}[newline])


def _node_files(r, newline):
    """The rendered node as [{path, text}]: hpp, cpp, mak (when the node has one) and the overview."""
    files = [(r["hpp_rel"], r["hpp"], newline), (r["cpp_rel"], r["cpp"], newline)]
    files.append((f"TISP_{r['model'].comp}_overview.html", r["overview"], "lf"))
    if r.get("mak_rel"):
        files.append((r["mak_rel"], r["mak"], "lf"))        # make needs LF
    return [{"path": path, "text": _convert_newline(text, nl)} for path, text, nl in files]


def generate(spec, *, newline=None, clang_format=None, fmt=True) -> dict:
    """Operator Spec (dict) -> {ok, errors, problems, warnings, pending, notes, master_json, kernel_spec, files}.

    master_json and kernel_spec are {name, text}; files are the node's [{path, text}] relative paths. A spec with
    problems (or a node the generator rejects) gives ok False and its problems; nothing here raises for them.
    newline: "lf" or "crlf" for the .hpp and .cpp (None: LF). clang_format: the executable; fmt False: skip it."""
    op, result = _checked(spec)
    if op is None:
        return result
    return generate_operator(op, newline=newline, clang_format=clang_format, fmt=fmt, checked=result)


def generate_operator(op, *, newline=None, clang_format=None, fmt=True, tisp_root=None,
                      checked=None) -> dict:
    """generate() for an Operator Spec already read as a CustomOperator. tisp_root: the SDK tisp tree whose
    cmake/.clang-format styles the node (default: the workspace's). checked: its _check_op result, when at hand."""
    result = checked or _check_op(op)
    if result["problems"]:
        return result
    desc = build(op)
    kspec, notes = kernel_spec(op)
    no_count = [n for n in notes if NO_C_COUNT in n]
    if no_count:        # the node's setParams/getParams would copy 0 elements
        result["problems"] = _problem_dicts((n, None) for n in no_count)
        result["errors"] = no_count
        return result
    result["pending"] = pending_schema_items(desc)
    result["master_json"] = {"name": f"{op.name}.json", "text": json.dumps(desc, indent=2) + "\n"}
    result["kernel_spec"] = {"name": f"{op.name}_kernel_spec.json", "text": json.dumps(kspec, indent=2) + "\n"}
    cf = kgen.find_clang_format(clang_format) if fmt else None
    try:
        r = render_node(kspec, cf, tisp_root)
    except kgen.SpecError as e:
        result["problems"] = [{"msg": f"TISP node: {e}", "field": None}]
        result["errors"] = [p["msg"] for p in result["problems"]]
        return result
    if not r["formatted"]:
        notes.append("clang-format not found or not run; format the node with tisp/cmake/.clang-format")
    result.update(ok=True, notes=notes + r["warnings"], files=_node_files(r, newline or "lf"))
    return result


def write(result, master_json_dir=None, tisp_dir=None, library=None) -> list:
    """Write a generate() result: the master JSON to master_json_dir/<name>.json, the node's hpp, cpp and makefile
    (not the overview) to tisp_dir. library "custom": flat in tisp_dir; any other: includes/ and src/<NS>/ as in
    the SDK. Returns the paths written; a result that is not ok writes nothing and raises ValueError."""
    if not result.get("ok"):
        raise ValueError("nothing to write: the generation has problems")
    items = []
    if master_json_dir is not None:
        items.append((pathlib.Path(master_json_dir), result["master_json"]["name"], result["master_json"]["text"]))
    if tisp_dir is not None:
        for f in result["files"]:
            if f["path"].endswith("_overview.html"):
                continue
            rel = f["path"].split("/")[-1] if library_rule(library, "own_makefile") else f["path"]
            items.append((pathlib.Path(tisp_dir), rel, f["text"]))
    written = []
    for base, rel, text in items:
        path = base.joinpath(*rel.split("/"))
        path.parent.mkdir(parents=True, exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="") as fh:
            fh.write(text)
        written.append(str(path))
    return written


# ----------------------------------------------------------------------------------------------------------------------
# What the front end (tisp_wrapper_registration_tool.py) calls: it imports this module only, so every generator reaches it here.
# The names imported above that it uses too (IntakeError, CustomOperator, load_intake, form_state, form_derived,
# upgrade_intake, warning_problems, tisp_class_full, tisp_names, vocabulary, GUI_GROUPS, the paths, render_node,
# write_rendered, register_include, find_clang_format, detect_newline, default_tisp_root, ...) are part of it.
# ----------------------------------------------------------------------------------------------------------------------

def operator_from_intake(intake) -> CustomOperator:
    """The CustomOperator of an Operator Spec dict (IntakeError when its fields are wrong)."""
    return from_dict(CustomOperator, intake, "intake")


def master_json(op: CustomOperator) -> dict:
    """The draft master JSON of op."""
    return build(op)


def kernel_spec_of(op: CustomOperator):
    """(kernel spec, notes) of op's TISP node."""
    return kernel_spec(op)


def import_master(desc):
    """(Operator Spec dict, notes on what the master JSON could not carry over) from a master JSON."""
    return intake_from_master(desc)


def _parser():
    p = argparse.ArgumentParser(description="Generate a TISP operator (master JSON, TISP node) from an Operator Spec; "
                                            "the JSON result goes to stdout.")
    p.add_argument("--spec", required=True, help="Operator Spec JSON file, or - for stdin")
    p.add_argument("--master-json-out", type=pathlib.Path, metavar="DIR", help="write DIR/<name>.json")
    p.add_argument("--tisp-out", type=pathlib.Path, metavar="DIR",
                   help="write the TISP node files (custom library: flat; else includes/ and src/<NS>/)")
    return p


def _read_spec(arg):
    text = sys.stdin.read() if arg == "-" else pathlib.Path(arg).read_text(encoding="utf-8")
    return json.loads(text)


def main(argv=None) -> int:
    args = _parser().parse_args(argv)
    try:
        spec = _read_spec(args.spec)
    except (OSError, ValueError) as e:
        print(f"error: cannot read {args.spec}: {e}", file=sys.stderr)
        return USAGE_ERROR
    try:
        result = generate(spec, newline="lf", fmt=False)
        if result["ok"] and (args.master_json_out or args.tisp_out):
            write(result, args.master_json_out, args.tisp_out, spec.get("library") if isinstance(spec, dict) else None)
    except (OSError, kgen.SpecError) as e:
        print(f"error: {e}", file=sys.stderr)
        return USAGE_ERROR
    except Exception as e:  # any unexpected failure is an internal error, not a traceback
        print(f"internal error: {e}", file=sys.stderr)
        return USAGE_ERROR
    print(json.dumps(result, indent=2))
    return OK if result["ok"] else SPEC_PROBLEMS


# CLI: --spec, --master-json-out, --tisp-out
if __name__ == "__main__":
    sys.exit(main())
