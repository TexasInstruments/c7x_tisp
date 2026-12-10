# Shared Operator Generator

Audience: TVM tool developers and the Signal Studio team.

## 1. Purpose

A custom operator is described by an **Operator Spec**: the intake JSON a form produces. Two artifacts are
generated from it:

- the **master JSON**: the operator descriptor that TVM registration, codegen and the signal-chain GUI read;
- the **TISP kernel**: the node `.hpp`, `.cpp` and `.mak` files and an overview page.

This document defines **one Python entry point** that turns an Operator Spec into both artifacts. Two front
ends use it:

| Front end | Who owns it | How it calls the entry point |
|---|---|---|
| **Internal tool** (`tools/custom_operator/operator_tool.py` + its web form) | TVM team | imports it; the selected library gates the form (`libraryFeatures`) |
| **Custom Generator (Signal Studio)** | Signal Studio team | runs the entry point's command line on the Operator Spec it saves (library `custom`) |

Both front ends run the same code. The rules come from the spec's `library`, not from a mode or profile:
a library `custom` spec is held to the same rules in either front end (see section 4).

## 2. Current State

- **Generators.** `tools/custom_operator/generators/` holds the modules listed under Target Design (the
  Operator Spec model, the master JSON generator, the TISP kernel generator and the entry point).
- **Operator Spec → kernel spec.** This step (`kernel_spec()` and its C-expression helpers) lived in the tool
  files, copied twice: in `internal_operator_tool.py` and in `custom_operator_tool.py` (about 500 duplicated
  lines). It now lives once, in `tisp_kernel_generator.py`.
- **Custom tool.** `custom_operator_tool.py` and its own form were a near-copy of the internal tool,
  narrowed to library `custom`, with an SDK-only install into `custom_modules/`. It was the reference given
  to Signal Studio.
- **Signal Studio.** Signal Studio re-implemented both generators in JavaScript
  (`customOperatorGenerator.js`, about 4,000 lines). That port has already drifted from Python: it has no
  string params and fewer parameter types, and no test compares the two.

```mermaid
flowchart LR
  IT[internal_operator_tool.py] -->|kernel_spec copy 1| G[master_json_generator.py<br/>tisp_kernel_generator.py]
  CT[custom_operator_tool.py] -->|kernel_spec copy 2| G
  SS[Signal Studio] --> JS[JS port, copy 3]
```

## 3. Target Design

```mermaid
flowchart LR
    subgraph FE["Front-End Tools"]
        IT["Internal Operator Tool (Form)"]
        SS["DSPZENO Signal Studio"]
    end

    SPEC[("Operator Spec")]
    OG["Operator Generator"]
    MJ["Master JSON"]
    VAL["Schema Validation"]
    TISP["TISP Source Code"]

    IT --> SPEC
    SS --> SPEC
    SPEC --> OG
    OG --> MJ --> VAL
    OG --> TISP
```


**Layers and import rules** (`tools/custom_operator/`; `test/tools/test_generator_architecture.py` enforces them
with `ast`, imports inside functions included)

```mermaid
flowchart TD
    FE["operator_tool.py + form/<br/>front end: HTTP server, form glue, targets, write/install, CLI"]
    OG["generators/operator_generator.py<br/>single entry point: load, check, generate"]
    MJ["generators/kernel_generator/master_json_generator.py<br/>Operator Spec to master JSON"]
    TK["generators/kernel_generator/tisp_kernel_generator.py<br/>Operator Spec to kernel spec to node files"]
    SP["spec/model.py<br/>shared Operator Spec model and checks"]
    GV["spec/vocabulary.py<br/>shared vocabulary"]

    FE --> OG
    OG --> MJ
    OG --> TK
    MJ --> SP
    TK --> SP
    SP --> GV
```

| Module | Holds | May import |
|---|---|---|
| `operator_tool.py` (+ `form/`) | Front end only: HTTP server, form <-> spec glue, targets and paths, write/install, CLI | `generators.operator_generator` only |
| `generators/operator_generator.py` | Single entry point. Input: an Operator Spec (`<name>_operator_spec.json` via the CLI, or a dict via `generate(spec)`). Loads/upgrades the spec, runs the checks, calls both generators, returns one result | `master_json_generator`, `tisp_kernel_generator`, `operator_spec` |
| `generators/kernel_generator/master_json_generator.py` | Operator Spec -> master JSON: build, import from an existing master JSON, pending schema items | `spec.model`, `spec.vocabulary` |
| `generators/kernel_generator/tisp_kernel_generator.py` | Operator Spec -> kernel spec (`kernel_spec` lives here) -> `.hpp` / `.cpp` / `.mak` / overview | `spec.model`, `spec.vocabulary` |
| `spec/model.py` | The shared Operator Spec model: dataclasses, load/upgrade, formula / dtype / variadic helpers, TISP naming, the spec checks | `spec.vocabulary` |
| `spec/vocabulary.py` | Shared vocabulary (the lists the form builds its selects from; the reserved stream axis names are `DEFAULT_AXES` in `spec/model.py`) | nothing |

- Imports go one way: tool -> `operator_generator` -> {`master_json_generator`, `tisp_kernel_generator`} ->
  `spec.model` -> `spec.vocabulary`.
- The two generators never import each other.
- No cross-module private (`_name`) imports: a helper used by another module is public.

**Rules**

- **The Operator Spec is the only input.** Both front ends write it, and neither re-implements generation.
- **`operator_generator.py` is the only file a front end calls.**
- **No profiles.** The rules come from the spec's `library`; per-library data (`libraryFeatures`,
  `libraryGroups` in `/api/info`) tells the form what to show or hide.
- **Front ends do what is specific to them:**
  - the internal tool serves the form and installs into the repo or a DSPZeno SDK;
  - Signal Studio keeps its own form, storage and install, and replaces its JS port with the command below.

**Python interface** (used by the internal tool)

| Call | Result |
|---|---|
| `generate(spec)` | `{ok, errors, problems[{msg, field}], warnings, pending, notes, master_json{name,text} or null, kernel_spec{name,text} or null, files[{path,text}]}`. It does not raise for problems in the spec. |
| `check(spec)` | `ok`, `errors`, `problems`, `warnings`, for live validation |

**Command line** (for Signal Studio)

```text
python tools/custom_operator/generators/operator_generator.py --spec SPEC.json|-
       [--master-json-out DIR] [--tisp-out DIR]
```

| Option | Meaning |
|---|---|
| `--spec` | The Operator Spec file; `-` reads it from stdin |
| `--master-json-out` | Write `DIR/<name>.json` |
| `--tisp-out` | Write the TISP node files: library `custom` flat in `DIR` (`TISP_<comp>.hpp/.cpp/.mak`), other libraries as `DIR/includes/TISP_<comp>.hpp` and `DIR/src/<NS>/TISP_<comp>.cpp` (+ `.mak`) |

The JSON result (`{ok, errors, problems, warnings, pending, notes, master_json, kernel_spec, files}`) is always
printed on stdout; the output is unformatted (no clang-format) with LF line ends. Without an `*-out` option nothing is
written. The kernel spec and overview appear only in the JSON.

Exit code 0 means ok, 1 spec problems (listed in the JSON), 2 usage or file error.

**Commands for the Signal Studio team** (no `--profile` option)

`TVM` is the TVM tree of the selected SDK (the folder that holds `tisp/operators`). `PY` is that tree's
virtual-environment Python: `TVM/.venv/bin/python`, or `TVM\.venv\Scripts\python.exe` on Windows. The
generators still import the `tisp` package, so this Python is required for now (open item).

```sh
# validate: live, while the user edits (read problems[] for the issues list)
"$PY" "$TVM/tools/custom_operator/generators/operator_generator.py" --spec - < spec.json

# preview: all generated files returned as JSON, nothing written
"$PY" "$TVM/tools/custom_operator/generators/operator_generator.py" --spec spec.json

# register: write the files, then install them as today
"$PY" "$TVM/tools/custom_operator/generators/operator_generator.py" --spec spec.json --master-json-out "$SDK/custom_modules/operators" --tisp-out "$SDK/custom_modules/<name>"
```

Signal Studio maps each `problems[].field` back to its form field, writes or installs the returned files,
and then retires `customOperatorGenerator.js`.

**Output locations**

| | Other libraries | Library `custom` |
|---|---|---|
| Master JSON | `<root>/tisp/operators/<name>.json` (repo, or `<sdk>/tvm/tisp/operators`) | currently `<sdk>/tvm/tisp/operators/<name>.json` |
| Node files | `TISP/includes/TISP_<comp>.hpp`, `TISP/src/<NS>/TISP_<comp>.cpp` / `.mak`; optional include in `tisp.hpp` | `<sdk>/custom_modules/<name>/`; shared makefile and `custom_modules.mak` written once |
| Drafts | `tools/custom_operator/data/output/<name>/` | n/a |
| Operator Spec | `tools/custom_operator/data/operator_spec/` | n/a |

Open item: Signal Studio writes the master JSON to `<sdk>/custom_modules/operators/` and the overview to
`<sdk>/tvm/docs/`. These are to be aligned.

## 4. Rules for library `custom`

These rules apply to every front end (internal tool and Signal Studio alike), because they come from the
library. The form gates them from `libraryFeatures` / `libraryGroups` in `/api/info`, and the generator
rejects a violating spec with the Operator Spec field named in each problem.

| Rule | Other libraries | Library `custom` |
|---|---|---|
| Operator ID | positive multiple of 100 | multiple of 100 in 600000..1000000 |
| Category / group | choose or create | fixed to `Custom` |
| Testing: tolerance, `signal_chain`, `sdk_cases`, `pyeval` | available | not available (testing section hidden); a spec containing them is a problem |
| Icon image upload (`gui.icon_file`) | available | not available (icon list only) |
| Multi-port, circular state, keep-values | available | not available |
| Install target | repo, or a DSPZeno SDK | DSPZeno SDK only: `custom_modules/<name>/` with the shared makefile and `custom_modules.mak`; the TVM dev repo target is hidden/refused |
| Parameter types | full set | full set (not limited): int8..uint64, `size_t`, float, double, bool, string, templated `T`/`TOut` |

**Open items**

- `bool` encoding: Python writes the dtype `bool`, while Signal Studio writes `int32` with 0/1.
- The generators still import the `tisp` package, so they need the TVM `.venv` Python.
- Master JSON and overview location: align with Signal Studio (see Output locations).
- `size_t` parameters: the core spec checks currently reject them, although custom operators are meant to
  allow them.
