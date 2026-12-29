#!/usr/bin/env python3
"""Internal operator tool: a TISP operator (audiolib, dsplib, fftlib) from an Operator Spec,
and the form that writes one.

    tools/tisp_registrator/
      tisp_wrapper_registration_tool.py         this file, the one to run: the front end only (the
                                        form's server --serve, form <-> spec glue, writing descriptor and
                                        node files, the command line). It imports generators/operator_generator.py only
      generators/
        operator_generator.py           the entry point: library rules, checks, generate(), the calls the front end makes
        spec/model.py                the Operator Spec: its fields, their checks, what the generators share
        master_json_generator.py        the draft master JSON from an Operator Spec, and the Operator Spec back from
                                        a master JSON (import)
        tisp_kernel_generator.py        the kernel spec from an Operator Spec, and the TISP node (.hpp, .cpp,
                                        overview) from a kernel spec
      form/
        operator_form.html, operator_form.js
                                        the internal intake form: opened through --serve
      data/
        operator_spec/                  Operator Specs (the form's Generate saves <name>_operator_spec.json here)
        html/                           node overviews (TISP_<name>_overview.html) of repository writes
        output/                         --draft output (below)

From one Operator Spec (operator_spec.json) this writes:

    data/output/<name>/<name>.json                 the draft master JSON (operator descriptor)
    data/output/<name>/<name>_kernel_spec.json     the TISP node spec (tisp_kernel_generator.py)
    data/output/<name>/tisp/includes/TISP_<name>.hpp, data/output/<name>/tisp/src/<NS>/TISP_<name>.cpp
                                            the TISP node, on the uniform constructor template
    data/output/<name>/tisp/TISP_<name>_overview.html

    python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py --serve                    # the form, with live preview
    python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py INTAKE.json                # e.g. a form's operator_spec.json
    python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py INTAKE.json --print       # master JSON to stdout only
    python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py INTAKE.json [--register] [--force]     # writes into this repository
    python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py INTAKE.json --draft                # data/output/<name>/ only

Unless --draft is given (the form's Generate files never is), the node is written to includes/ and src/<NS>/, the master
JSON to jsons/<NS>/<name>.json, and the overview to data/html/; no other JSON is kept in data/. An operator already in
the repository is replaced only with --force. The data/output/<name>/ files above are for --draft.

What the form offers follows the selected library (GET /api/info libraryFeatures, operator_generator.LIBRARY_FEATURES);
library custom is not written into this repository.

Uses the standard library only (clang-format when found); jsonschema is used when installed to list the schema
items still to be completed.
"""

import argparse
import dataclasses
import json
import os
import pathlib
import sys
from typing import Optional

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2]))
from tools.tisp_registrator.generators import operator_generator as og  # noqa: E402  (tools/tisp_registrator/generators/: the only generator module used)
from descriptors.descriptor_eval import FORMULA_FUNCS  # noqa: E402  (the formula functions, for the formula editor)

REPO_ROOT, TOOL_DIR, OPERATORS_DIR, INTAKE_DIR, DEFAULT_OUTPUT_DIR, HTML_DIR = (
    og.REPO_ROOT, og.TOOL_DIR, og.OPERATORS_DIR, og.INTAKE_DIR, og.DEFAULT_OUTPUT_DIR, og.HTML_DIR)

FORM_PAGE = TOOL_DIR / "form" / "operator_form.html"
FORM_SCRIPT = TOOL_DIR / "form" / "operator_form.js"

# Everything is written into the repository the tool sits in (REPO_ROOT): the node into includes/ and src/<NS>/, the
# master JSON into jsons/<NS>/.
def repo_problem(op) -> Optional[str]:
    """Why op cannot be written into this repository, or None: a library without the repo_target feature (custom)."""
    if not og.features_for(op.library)["repo_target"]:
        return f"A {op.library} library operator is not written into this repository"
    return None


def descriptor_path(op, operators_dir=None) -> pathlib.Path:
    """Where op's master JSON goes: <operators dir>/<NS>/<name>.json."""
    return pathlib.Path(operators_dir or OPERATORS_DIR) / og.LIBRARY_INFO[op.library]["ns"] / f"{op.name}.json"



# ----------------------------------------------------------------------------------------------------------------------
# TISP node: the kernel spec (tisp_kernel_generator.py) from the same intake
# ----------------------------------------------------------------------------------------------------------------------

def node_collision(op, tisp_root=None) -> Optional[str]:
    """A note when the repository already has a node header of this name."""
    token, _ = og.tisp_names(op.name)
    header = pathlib.Path(tisp_root or REPO_ROOT) / "includes" / f"TISP_{token}.hpp"
    if header.exists():
        return (f"{header.name} already exists ({header}); writing the node needs --force and replaces it. "
                f"Choose another name for a new operator")
    return None


def descriptor_collision(op, operators_dir=None) -> Optional[str]:
    """A note when the repository already has this operator's descriptor."""
    path = descriptor_path(op, operators_dir)
    if path.exists():
        return f"{path.name} already exists ({path}); writing it replaces it only with --force (the form's Overwrite)"
    return None


def _as_intake_dict(o):
    """Convert og.CustomOperator into a clean operator_spec dictionary."""
    if dataclasses.is_dataclass(o):
        return {f.name: _as_intake_dict(getattr(o, f.name))
                for f in dataclasses.fields(o)
                if f.init and getattr(o, f.name) is not None}
    elif isinstance(o, list):
        return [_as_intake_dict(x) for x in o]
    elif isinstance(o, dict):
        return {k: _as_intake_dict(v) for k, v in o.items()}
    return o


def operator_spec_path(name: str) -> pathlib.Path:
    """Where a generation keeps its Operator Spec: data/operator_spec/<name>_operator_spec.json ($OPERATOR_SPEC_DIR
    overrides the folder, e.g. for tests)."""
    base = pathlib.Path(os.environ["OPERATOR_SPEC_DIR"]) if os.environ.get("OPERATOR_SPEC_DIR") else INTAKE_DIR
    return base / f"{name}_operator_spec.json"


def save_operator_spec(name: str, intake: dict) -> pathlib.Path:
    """Every generation keeps its Operator Spec (form and command line)."""
    path = operator_spec_path(name)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(intake, indent=2) + "\n")
    return path


def generate(op: og.CustomOperator, out_dir=DEFAULT_OUTPUT_DIR, tisp_root=None, force=False, register=False,
             cf=None, emit_node=True, install_descriptor=None, operators_dir=None):
    """Write op's master JSON, operator spec, kernel spec and TISP node into this repository, or a draft in out_dir.
    Returns (written paths, notes)."""
    wrong = og.all_problems(op)
    if wrong:
        raise og.IntakeError([m for m, _ in wrong])
    out_dir = pathlib.Path(out_dir)
    target_operators_dir = pathlib.Path(operators_dir) if operators_dir else OPERATORS_DIR
    notes = []
    if out_dir.resolve() == target_operators_dir.resolve():
        # The catalog holds descriptors only: the draft files go to data/output/<name>/ as usual
        install_descriptor = True
        out_dir = DEFAULT_OUTPUT_DIR
        notes.append(f"{target_operators_dir} is the operator catalog: the master JSON is installed there, "
                     f"the other files written to {DEFAULT_OUTPUT_DIR}/{op.name}/")
    # Place each operator in its own dedicated subfolder (e.g. data/output/<name>/)
    if out_dir.name != op.name:
        out_dir = out_dir / op.name
    desc = og.master_json(op)
    spec, spec_notes = og.kernel_spec_of(op)
    no_count = [n for n in spec_notes if og.NO_C_COUNT in n]
    if emit_node and no_count:     # the node's setParams/getParams would copy 0 elements
        raise og.IntakeError(no_count)
    notes += spec_notes
    collision = node_collision(op, tisp_root)
    if collision:
        notes.append(collision)

    # Into the catalog: refused before anything is written, and written after the node
    live_master = None
    if install_descriptor or (tisp_root and install_descriptor is not False):
        live_master = descriptor_path(op, target_operators_dir)
        if live_master.exists() and not force:
            try:
                rel = live_master.relative_to(REPO_ROOT)
            except ValueError:
                rel = live_master
            raise og.IntakeError([f"Descriptor {rel} exists; use --force to overwrite"])
    written = []
    if not tisp_root:      # a draft keeps its JSONs; a repository write leaves nothing but the overview in data/
        out_dir.mkdir(parents=True, exist_ok=True)
        master_path = out_dir / f"{op.name}.json"
        master_path.write_text(json.dumps(desc, indent=2) + "\n")
        written.append(str(master_path))
        (out_dir / f"{op.name}_kernel_spec.json").write_text(json.dumps(spec, indent=2) + "\n")
    if emit_node:
        r = og.render_node(spec, cf, tisp_root)
        if tisp_root:
            newline = og.detect_newline(tisp_root)
            written += og.write_rendered(r, tisp_root, str(HTML_DIR), newline, force)
            if register:
                added = og.register_include(tisp_root, r["model"].comp, newline)
                notes.append(("registered in" if added else "already in") + " includes/tisp.hpp")
        else:
            # A draft in data/output/<name>/tisp is regenerated each time
            written += og.write_rendered(r, str(out_dir / "tisp"), str(out_dir / "tisp"), "\n", True)
        if not r["formatted"]:
            notes.append("clang-format not found or not run; format the node with tisp/cmake/.clang-format")
        notes += r["warnings"]
    if live_master is not None:
        live_master.parent.mkdir(parents=True, exist_ok=True)
        live_master.write_text(json.dumps(desc, indent=2) + "\n")
        written.append(str(live_master))
    return written, notes


# ----------------------------------------------------------------------------------------------------------------------
# The form's API: the page shows what these return, so it holds no generator logic of its own
# ----------------------------------------------------------------------------------------------------------------------

def form_result(intake, cf=None, tisp_root=None):
    """Everything the form shows for an Operator Spec: its problems (each with the Operator Spec field it is
    about), every generated file, the notes, and the values it derives. With problems, only those and the
    derived values (and the library this repository does not take, repo_problem). An older Operator Spec's code comes back upgraded (_upgrade_intake) as upgradedCode, for the
    form's code boxes."""
    out = {"problems": [], "notes": [], "pending": []}
    if isinstance(intake, dict):
        upgraded = og.upgrade_intake(intake)
        if upgraded is not intake:
            out["upgradedCode"] = upgraded["code"]
    try:
        op = og.operator_from_intake(intake)
    except og.IntakeError as e:
        out["problems"] = [{"msg": m, "field": None} for m in e.errors]
        return out
    out["derived"] = og.form_derived(op)
    out["warnings"] = [{"msg": m, "field": f} for m, f in og.warning_problems(op)]
    problems = og.all_problems(op)
    if problems:
        out["problems"] = [{"msg": m, "field": f} for m, f in problems]
        return out
    wrong_target = repo_problem(op)
    if wrong_target:
        out["problems"] = [{"msg": wrong_target, "field": None}]
        return out
    desc = og.master_json(op)
    spec, notes = og.kernel_spec_of(op)
    notes += [n for n in (descriptor_collision(op),) if n]
    out.update({"className": og.tisp_class_full(op), "masterJson": json.dumps(desc, indent=2) + "\n",
                "kernelSpecJson": json.dumps(spec, indent=2) + "\n", "pending": og.pending_schema_items(desc),
                "notes": notes})
    try:
        r = og.render_node(spec, cf, tisp_root)
    except og.SpecError as e:
        out["problems"] = [{"msg": f"TISP node: {e}", "field": None}]
        return out
    out["node"] = {"hppRel": r["hpp_rel"], "cppRel": r["cpp_rel"], "hpp": r["hpp"], "cpp": r["cpp"],
                   "overview": r["overview"], "comp": r["model"].comp,
                   **({"makRel": r["mak_rel"], "mak": r["mak"]} if r.get("mak_rel") else {})}
    out["formatted"] = bool(r["formatted"])
    out["notes"] = notes + r["warnings"]
    return out


def form_import(body):
    """An imported master JSON ({"master": ...}) or Operator Spec ({"spec": ...}) for the form: the Operator Spec,
    the notes on what a master JSON could not carry over, and each state's form fields."""
    if "master" in body:
        intake, notes = og.import_master(body["master"])
        problems = og.import_problems(body["master"])
    else:
        problems = []
        intake, notes = body.get("spec"), []
        if isinstance(intake, dict):
            intake = og.upgrade_intake(intake)        # an older spec's code, in the current fields and names
    if not isinstance(intake, dict):
        raise ValueError("the file is not an Operator Spec")
    states = [og.form_state(st) for st in intake.get("states") or [] if isinstance(st, dict)]
    return {"intake": intake, "notes": notes, "states": states, "problems": problems}


def form_info(cf):
    """What the form needs once: the features (and per library, libraryFeatures and libraryGroups: what each library
    switches off or fixes), the repository the files go to, and its lists."""
    libs = tuple(lib for lib in og.LIBRARIES if og.features_for(lib)["repo_target"])    # custom is not written here
    return {"features": og.form_features(),
            "libraryFeatures": {lib: og.features_for(lib) for lib in libs},
            "libraryGroups": dict(og.LIBRARY_GUI_GROUPS),
            "streamAxes": {"samples": og.DEFAULT_AXES[1], "channels": og.DEFAULT_AXES[0]},
            "vocabulary": og.vocabulary(libs),
            "formulaFunctions": [{"name": n, "usage": f.usage, "minArgs": f.min_args, "maxArgs": f.max_args}
                                 for n, f in FORMULA_FUNCS.items()],
            "guiGroups": list(og.GUI_GROUPS),
            "valueGenerators": list(og.value_generators().values()),
            "valueFunctions": list(og.value_functions().values()),
            "repoRoot": str(REPO_ROOT), "clangFormat": bool(cf)}


# ----------------------------------------------------------------------------------------------------------------------
# Local server (--serve): the form page, its API, and writing the files
# ----------------------------------------------------------------------------------------------------------------------

def form_write(body, intake, cf) -> dict:
    """Write what the form generated (POST /api/write): the Operator Spec into data/operator_spec/, the node into
    this repository's includes/ and src/<NS>/, the master JSON into jsons/<NS>/. Returns {written, notes}."""
    op = og.operator_from_intake(intake)
    wrong = og.all_problems(op)
    if wrong:
        raise og.IntakeError([m for m, _ in wrong])
    if repo_problem(op):
        raise og.IntakeError([repo_problem(op)])
    written, notes = generate(op, tisp_root=str(REPO_ROOT), force=bool(body.get("force")),
                              register=bool(body.get("register")), cf=cf, install_descriptor=True)
    intake_path = save_operator_spec(op.name, intake)
    # The kernel spec is the node generator's input, not one of the operator's files
    shown = [str(intake_path)] + [w for w in written if not w.endswith("_kernel_spec.json") and w != str(intake_path)]
    return {"written": shown, "notes": notes}


def serve(port, cf, open_browser):
    """The form and its API; every file is written into this repository (REPO_ROOT)."""
    import http.server
    import webbrowser

    hosts = {f"127.0.0.1:{port}", f"localhost:{port}"}
    pages = {"/": (FORM_PAGE, "text/html"), "/index.html": (FORM_PAGE, "text/html"),
             "/operator_form.js": (FORM_SCRIPT, "text/javascript")}

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, fmt, *args):
            pass

        def trusted(self, post):
            # The server can write into the repo, so it answers only its own page:
            # a request from another site (or a rebound DNS name) has a foreign Origin or Host, and a
            # cross-site form post cannot send application/json without a preflight we never grant.
            if self.headers.get("Host") not in hosts:
                return False
            origin = self.headers.get("Origin")
            if origin is not None and origin not in {f"http://{h}" for h in hosts}:
                return False
            if post and not (self.headers.get("Content-Type") or "").startswith("application/json"):
                return False
            return True

        def send_json(self, obj, status=200):
            data = json.dumps(obj).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            if not self.trusted(post=False):
                self.send_error(403)
            elif self.path in pages:
                path, kind = pages[self.path]
                data = path.read_bytes()
                self.send_response(200)
                self.send_header("Content-Type", f"{kind}; charset=utf-8")
                self.send_header("Cache-Control", "no-store")   # always the files as they are on disk
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
            elif self.path == "/api/info":
                self.send_json({"ok": True, **form_info(cf)})
            else:
                self.send_error(404)

        def do_POST(self):
            if not self.trusted(post=True):
                self.send_error(403)
                return
            try:
                length = int(self.headers.get("Content-Length") or 0)
                body = json.loads(self.rfile.read(length) or b"{}")
                intake = body.get("intake") or {}
                if self.path == "/api/generate":
                    self.send_json({"ok": True, **form_result(intake, cf, str(REPO_ROOT))})
                elif self.path == "/api/import":
                    self.send_json({"ok": True, **form_import(body)})
                elif self.path == "/api/write":
                    self.send_json({"ok": True, **form_write(body, intake, cf)})
                else:
                    self.send_json({"ok": False, "error": "unknown endpoint"}, 404)
            except og.IntakeError as e:
                self.send_json({"ok": False, "error": "; ".join(e.errors)})
            except (og.SpecError, OSError, ValueError) as e:
                self.send_json({"ok": False, "error": str(e)})

    try:
        server = http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler)
    except OSError as e:
        print(f"port {port} is not available ({e.strerror}); pass --port", file=sys.stderr)
        return 1
    url = f"http://127.0.0.1:{port}/"
    print(f"{og.TOOL_LABEL}: {url}\n"
          f"Writing into: {REPO_ROOT}\n"
          f"clang-format: {cf or 'not found'}\nPress Ctrl+C to stop.", flush=True)
    if open_browser:
        webbrowser.open(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        server.server_close()
    return 0


def _parser():
    parser = argparse.ArgumentParser(
        description="Generate a TISP operator (draft master JSON and TISP node) from an Operator Spec "
                    "(operator_spec.json), or serve the form that writes one (--serve).")
    parser.add_argument("intake", type=pathlib.Path, nargs="?", help="Operator spec JSON file (operator_spec.json)")
    parser.add_argument("--out", type=pathlib.Path,
                        help=f"Output directory (default: {DEFAULT_OUTPUT_DIR.relative_to(REPO_ROOT)})")
    parser.add_argument("--print", action="store_true", help="Print the master JSON instead of writing anything")
    parser.add_argument("--dump-spec", action="store_true", help="Print the kernel spec JSON instead of writing anything")
    parser.add_argument("--no-node", action="store_true", help="Write the master JSON and kernel spec only")
    parser.add_argument("--tisp-root", type=pathlib.Path,
                        help="Write the node into this tisp tree (includes/, src/<NS>/) (default: this repository)")
    parser.add_argument("--draft", action="store_true",
                        help="Write only a draft into data/output/<name>/ instead of this repository "
                             "(default: the node into includes/ and src/<NS>/, the master JSON into jsons/<NS>/)")
    parser.add_argument("--register", action="store_true", help="Add the node's header to includes/tisp.hpp "
                        "")
    parser.add_argument("--force", action="store_true", help="Overwrite node files and the descriptor already in the repository")
    parser.add_argument("--install-descriptor", action="store_true",
                        help=f"Write the master JSON descriptor directly into {OPERATORS_DIR.relative_to(REPO_ROOT)}/<name>.json")
    parser.add_argument("--operators-dir", type=pathlib.Path,
                        help=f"Directory to write the master JSON descriptor (default: {OPERATORS_DIR.relative_to(REPO_ROOT)})")
    parser.add_argument("--clang-format", help="clang-format to run on the node (found on PATH when omitted)")
    parser.add_argument("--no-format", action="store_true", help="Do not run clang-format")
    parser.add_argument("--serve", action="store_true", help="Serve the intake form with live preview and a "
                        "Generate button at http://127.0.0.1:<port>/")
    parser.add_argument("--port", type=int, default=8765, help="Port for --serve (default 8765)")
    parser.add_argument("--no-browser", action="store_true", help="With --serve, do not open a browser")
    return parser


def _write(args, op, cf, tisp_root):
    if args.draft:      # data/output/<name>/ only, nothing in the repository
        return generate(op, out_dir=args.out or DEFAULT_OUTPUT_DIR, tisp_root=tisp_root, force=args.force,
                        register=args.register, cf=cf, emit_node=not args.no_node,
                        install_descriptor=args.install_descriptor, operators_dir=args.operators_dir)
    return generate(op, out_dir=args.out or DEFAULT_OUTPUT_DIR, tisp_root=tisp_root or str(REPO_ROOT), force=args.force,
                    register=args.register, cf=cf, emit_node=not args.no_node, install_descriptor=True,
                    operators_dir=args.operators_dir)


def _run(args, cf, tisp_root):
    """Load the Operator Spec and print or write it; returns (written, notes, master JSON)."""
    op = og.load_intake(args.intake)
    wrong = og.all_problems(op)
    if wrong:
        raise og.IntakeError([m for m, _ in wrong])
    if args.print or args.dump_spec:
        out = og.master_json(op) if args.print else og.kernel_spec_of(op)[0]
        sys.stdout.write(json.dumps(out, indent=2) + "\n")
        return None
    if repo_problem(op):
        raise og.IntakeError([repo_problem(op)])
    written, notes = _write(args, op, cf, tisp_root)
    saved = operator_spec_path(op.name)
    if args.intake.resolve() != saved.resolve():        # the spec given on the command line, kept as written
        saved = save_operator_spec(op.name, json.loads(args.intake.read_text()))
    return [str(saved)] + list(written), notes, og.master_json(op)


def main(argv=None) -> int:
    parser = _parser()
    args = parser.parse_args(argv)
    cf = None if args.no_format else og.find_clang_format(args.clang_format)
    tisp_root = str(args.tisp_root.resolve()) if args.tisp_root else None
    if args.serve:
        return serve(args.port, cf, not args.no_browser)
    if args.intake is None:
        parser.error("an intake JSON is required (or --serve)")
    if args.register and args.draft and not tisp_root:
        parser.error("--register does not apply to a --draft")

    try:
        done = _run(args, cf, tisp_root)
    except og.IntakeError as e:
        print(f"{args.intake}: {len(e.errors)} problem(s) in the intake fields:", file=sys.stderr)
        for msg in e.errors:
            print(f"  - {msg}", file=sys.stderr)
        return 1
    except (og.SpecError, OSError) as e:
        print(f"error: {e}", file=sys.stderr)
        return 1
    if done is None:
        return 0
    written, notes, desc = done
    for path in written:
        print(f"Wrote {path}")
    for note in notes:
        print(f"note: {note}")
    pending = og.pending_schema_items(desc)
    if pending:
        print(f"Draft: {len(pending)} master JSON item(s) still to be completed "
              "(jsons/docs/master_json_reference.md):", file=sys.stderr)
        for msg in pending:
            print(f"  - {msg}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
