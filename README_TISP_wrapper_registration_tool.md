# Internal Operator Tool

Generates a TISP operator (audiolib, dsplib, fftlib, mathlib) from an **Operator Spec** (a JSON file), either from the
command line or through a browser form with live preview. Standard library only; `clang-format` is used when found.

## What it writes

All files go into this TISP repository (paths relative to the repo root):

| File | Location |
|---|---|
| `TISP_<name>.hpp` (node header) | `includes/` |
| `TISP_<name>.cpp` (node source) | `src/<LIB>/` |
| `<name>.json` (master JSON / operator descriptor) | `operators/<LIB>/` |
| `<name>_operator_spec.json` (the Operator Spec) | `tools/tisp_registrator/data/operator_spec/` |
| `TISP_<name>_overview.html` (overview page) | `tools/tisp_registrator/data/html/` |

Existing files are replaced only with `--force` (the form's *Overwrite*).

## Quick start

Run from the repo root.

### Option 1: the form (recommended for new operators)

```bash
python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py --serve
```

Opens `http://127.0.0.1:8765/`. Fill in the fields, check the live preview, then press **Generate** / **Write**.
The form can also **Import Master JSON** to load an existing operator back into an Operator Spec.

- `--port N` changes the port (default 8765).
- `--no-browser` does not open a browser (use this over SSH, then open the URL yourself).

The server answers only its own page on `127.0.0.1`/`localhost`; other origins are rejected.

### Option 2: from an existing Operator Spec

```bash
python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py tools/tisp_registrator/data/operator_spec/gain_nch_operator_spec.json
```

Examples of specs are in [data/operator_spec/](data/operator_spec/).

## Command-line options

```
tisp_wrapper_registration_tool.py [SPEC.json] [options]
```

| Option | Effect |
|---|---|
| `SPEC.json` | Operator Spec to generate from (required unless `--serve`) |
| `--print` | Print the master JSON to stdout; write nothing |
| `--dump-spec` | Print the kernel spec JSON to stdout; write nothing |
| `--no-node` | Write only the master JSON and Operator Spec (no `.hpp`/`.cpp`/overview) |
| `--register` | Add the node's header to `includes/tisp.hpp` |
| `--force` | Overwrite existing files |
| `--clang-format PATH` | Use this `clang-format` (found on `PATH` when omitted) |
| `--no-format` | Do not run `clang-format` |
| `--serve` | Serve the intake form |
| `--port N` / `--no-browser` | Options for `--serve` |

Common recipes:

```bash
# Preview the master JSON without touching the repo
python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py my_op_operator_spec.json --print

# Generate everything and register the header in tisp.hpp
python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py my_op_operator_spec.json --register

# Regenerate after editing the spec
python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py my_op_operator_spec.json --force
```

## Operator Spec overview

Top-level fields (see [gain_nch_operator_spec.json](data/operator_spec/gain_nch_operator_spec.json) for a full example):

| Field | Meaning |
|---|---|
| `name`, `id`, `library`, `description`, `display_name` | Identity. `library` is one of `audiolib`, `dsplib`, `fftlib`, `mathlib` |
| `supported_layouts`, `default_layout` | `interleaved` / `planar` |
| `supported_devices`, `supported_socs` | e.g. `AM62D`, `AM275` |
| `inputs`, `outputs` | Ports: `name`, `channels`, `block_size`, `dtypes`; outputs may use `same_as_input` |
| `states`, `scratch` | Persistent state buffers (size / alignment / circular / clear-on-reset) and scratch memory |
| `build_time_params` | Parameters fixed when the node is built |
| `runtime_params` | Parameters settable at run time: `name`, `type`, `array`, `size`, `value`, `min`, `max`, `gui_widget`, `tooltip` |
| `bypass` | Whether the node supports bypass |
| `gui` | Group and icon used by the GUI |
| `code` | `includes`, `construction_code`, `execute_code`, `apply_params_code`, `global_definition`, `uses` (the C++ spliced into the node) |
| `pyeval` | Python reference model used for evaluation |
| `sdk_cases` | CSV of test cases and how its columns map to parameters |
| `tolerance`, `signal_chain` | Test tolerance and signal-chain category |

Fields are checked on load; every problem is listed with the field it concerns.

## After generating

1. **Check the output.** Notes are printed as `note: ...`. A `Draft: N master JSON item(s) still to be completed`
   message (stderr) means the master JSON still has schema items to fill in; follow
   `docs/custom_operator/custom_operator_registration_module.md`, section *From Draft to Registered Operator*.
2. **Format.** If `clang-format` was not found, format the node with `cmake/.clang-format`.
3. **Register.** Use `--register` (or add `#include "TISP_<name>.hpp"` to `includes/tisp.hpp` yourself).
4. **Build** the repository so the new node and master JSON are picked up.

## Troubleshooting

| Message | Cause / fix |
|---|---|
| `<spec>: N problem(s) in the intake fields` | The spec is invalid; fix each listed field |
| `<path> exists; use --force to overwrite` | A generated file is already there; pass `--force` |
| `already in the repository; writing replaces it only with --force` | Same, shown by the form as a warning |
| Error about a missing element count (`setParams/getParams`) | An array parameter has no C-side size; give it a `size` or use `--no-node` |
| `clang-format not found or not run` | Install it, pass `--clang-format PATH`, or format manually |

## Layout of this directory

```
tisp_wrapper_registration_tool.py      entry point: CLI, file writing, form server
generators/
  master_json_generator.py     Operator Spec fields, validation, master JSON (build)
  operator_generator.py        Operator Spec -> kernel spec -> TISP node
  tisp_kernel_generator.py     renders the node .hpp/.cpp and overview HTML
  value_sources/               default/test value generators
form/                          intake form (HTML + JS)
data/operator_spec/            Operator Specs (inputs and saved copies)
data/html/                     generated overview pages
```
