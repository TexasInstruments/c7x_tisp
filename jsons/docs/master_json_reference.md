# TISP Operator Master JSON Reference

| Item | Detail |
| :--- | :--- |
| File | `tisp/operators/<name>.json`, the specification of one TISP operator |
| Covers | Identity, signal ports, parameters, memory, TVM registration, C++ constructor call, GUI properties, test metadata |
| Schema | `tisp/operators/schemas/operator_v1.schema.json` |
| Closed objects | Most objects are closed: a key not listed here is rejected |
| Table columns | Field, Description, Type, Required (Yes / No / Conditional), Values/Example; a nested field is written `parent.child` |

## Top-Level Structure

| Section | Key | Contents |
| :--- | :--- | :--- |
| 1 | root | Root metadata |
| 2, 3 | `signal_inputs`, `signal_outputs` | Signal ports |
| 4 | `parameters` | Four groups, Sections 5 to 8 |
| 5 | `construction_constants` | Build-time scalars |
| 6 | `config_params` | GUI-set settings |
| 7 | `embedded_params` | Array constants |
| 8 | `codegen_params` | Codegen-computed values |
| 9 | `memory` | Buffer planning |
| 10 | `tvm` | Relay registration |
| 11 | `codegen` | C++ constructor call |
| 12 | `gui` | GUI node library |
| 13 | `test` | Test metadata |

---

## 1. Root Level

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `$schema` | Path to the schema. | string | Yes | `"./schemas/operator_v1.schema.json"` |
| `schema_version` | Schema version. | string | Yes | `"1.0"` |
| `name` | Canonical operator name; must match the file name. | string | Yes | `^[A-Za-z_][A-Za-z0-9_]*$`, e.g. `"gain_nch"` |
| `master_id` | Operator type ID used by the GUI. | integer | Yes | Positive multiple of 100, unique across descriptors, e.g. `800` |
| `display_name` | Name shown in the GUI and documentation. | string | No | `"FIR Filter"` |
| `doc_path` | Path from the repository root to the operator's HTML page. | string | No | `"docs/html/operators/gain_nch.html"` |
| `library` | SDK library of the kernel. `fftlib` reserves the FFT twiddle arena. `custom` marks a user-written kernel that is not in the SDK. | string | Yes | `"audiolib"`, `"dsplib"`, `"fftlib"`, `"custom"` |
| `supported_layouts` | Signal layouts the kernel accepts. | array | Yes | `"interleaved"` and/or `"planar"` |
| `supported_socs` | SoCs the operator targets (used by the generator). | array | No | `"AM62D"` and/or `"AM275"` |
| `supported_devices` | SoCs the node is built for (library files, GUI device filter). Without it the operator is not restricted. | array | No | `"AM62D"` and/or `"AM275"` |
| `signal_inputs`, `signal_outputs`, `parameters`, `memory`, `tvm`, `codegen` | The sections below. | arrays and objects | Yes | Sections 2, 3, 4, 9, 10, 11 |
| `gui`, `test` | The sections below. | objects | No | Sections 12, 13 |

## 2. signal_inputs

- Signal inputs are the first Relay arguments, in `index` order.
- A variadic port (for example `concat`'s inputs) is one Relay argument holding a tuple of streams.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `index` | Port position. | integer | Yes | `0`, `1`, ... |
| `name` | Port name. Its pointer is the constructor argument `<name>_ptr` (`<name>_ptrs` if variadic). | identifier | Yes | `"input"` |
| `description` | Free text. | string | No | |
| `supported_dtypes` | Dtypes the port accepts. | array | Yes | `float32`, `float64`, `int8`, `uint8`, `int16`, `uint16`, `int32`, `uint32`, `int64`, `uint64` |
| `dtype_from` | Pins this port to the dtype of template input k (an input named in `codegen.template_from`). Without it, a port with several dtypes shares the first template input with the same `supported_dtypes`. | integer | No | `0` |
| `shape_spec` | Axis names of the port. Give `dims`, or `interleaved` and/or `planar`, not both. | object | Yes | Fields below |
| `shape_spec.interleaved` | Axis names in interleaved layout. | array of string | Conditional: this or `planar`, unless `dims` | `["num_samples", "num_channels"]`; variadic: `["num_samples", "num_channels[i]"]` |
| `shape_spec.planar` | Axis names in planar layout (the reverse of `interleaved`). | array of string | Conditional: this or `interleaved`, unless `dims` | `["num_channels", "num_samples"]` |
| `shape_spec.dims` | Axis names for a port with no audio layout. | array of string | Conditional: instead of `interleaved`/`planar` | `["rows", "cols"]` (mat_trans) |
| `shape_spec.is_variadic` | The port is a tuple of streams. Needs `total_elements`. | boolean | No (needs `total_elements`) | `true` |
| `shape_spec.total_elements` | Parameter holding the stream count. Needs `is_variadic`. | string | No (needs `is_variadic`) | `"num_inputs"` |
| `gui.label` | Port label on the canvas. | string | No | `"In"` |

## 3. signal_outputs

- The type relation derives the output shape from `shape_spec` and the output dtype from `dtype`.
- A variadic port (for example `split`'s outputs) is a tuple of streams.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `index` | Port position. | integer | Yes | `0`, `1`, ... |
| `name` | Port name; pointer argument as for inputs. | identifier | Yes | `"output"` |
| `description` | Free text. | string | No | |
| `shape_spec` | Axis names, as for inputs, but an axis may be an expression. | object | Yes | `"sum(num_channels)"` (concat), `"out_channels_list[i]"` (split), `"2 * fft_size if out_mode == 1 else fft_size + 2"` (rfft) |
| `dtype` | Output dtype rule; each output has its own. | object | Yes | Fields below |
| `dtype.mode` | How the dtype is found. `relation`: same as an input. `parameter`: from a parameter. `fixed`: always `specifier`. `map`: looked up in `dtype_map`. | string | Yes | `"relation"`, `"parameter"`, `"fixed"`, `"map"` |
| `dtype.specifier` | `relation`: `"same"`. `parameter`: the parameter's `parameter_name`. `fixed`: a dtype name. `map`: `"input_dtype"`. | string | Yes | `"same"`, `"output_dtype"`, `"int16"`, `"input_dtype"` |
| `dtype.index` | Input whose dtype is used (`relation` and `map` modes). Default: input 0. | integer | No | `1` |
| `dtype.unspecified_dtype` | `parameter` mode: input dtype to output dtype, used when the parameter is not supplied. | object | No | `{"int32": "float32", "float32": "int32"}` |
| `dtype.allowed_dtypes` | `parameter` mode: output dtypes the kernel supports per input dtype; any other pair is rejected. | object | No | `{"int16": ["float32", "float64"]}` |
| `dtype.dtype_map` | `map` mode: output dtype per input dtype, one entry per kernel instantiation; an unlisted input dtype is rejected. | object | No | `{"int8": "uint8", "float32": "uint32"}` |
| `dtype_from` | Gives this port the dtype of templated output k, whatever its own `dtype` says. | integer | No | `0` |
| `gui.label` | Port label on the canvas. | string | No | `"Out"` |

## 4. parameters

| Rule | Meaning |
| :--- | :--- |
| Lists | `construction_constants`, `config_params`, `embedded_params`, `codegen_params` are all required; use `[]` for an empty one |
| Relay argument order | Positions `0 … n-1`: signal inputs first (by `index`), then embedded params and construction constants (by `relay_input_index`) |
| `description` | Parameter objects have no `description` key (only signal ports, `codegen_params` and `memory` entries do) |
| `gui` | If a parameter has a `gui` object, its `tooltip` is required |

## 5. construction_constants

- Scalar values fixed at build time.
- Each is a Relay argument (a scalar constant) at its `relay_input_index`, so pyeval and the kernel both get its value.
- Integer constants are also copied into the call's attributes, where the type relation reads them.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `relay_input_index` | Position among the Relay arguments. | integer ≥ 0 | Yes | `1` |
| `name` | Human-readable name. | string | Yes | `"Filter Taps"` |
| `parameter_name` | Identifier; the constructor argument name. | identifier | Yes | `"filterSize"` |
| `dtype` | Value type. | string | Yes | `float32`, `float64`, `bool`, `int8`, `uint8`, `int16`, `uint16`, `int32`, `uint32`, `int64`, `uint64`, `string` |
| `default` | Value used when not supplied. | integer, number or string | Yes | `4` |
| `constraints` | Inclusive range, checked when a chain is loaded. | object | No | `{"min": 1, "max": 64}` (both keys required) |
| `enum` | Allowed values and labels; `default` must be one of the keys. | object | No | `{"0": "Planar", "1": "Interleaved"}` |
| `tunable` | Runtime tuning; omit if not tunable. | object | No | `{"enabled": true, "param_id": 3}` (`param_id`: integer, unique in the operator) |
| `ctor_field` | Sets a field of a uniform-constructor struct (see [Uniform constructor template](#uniform-constructor-template)). The field is the `parameter_name`. | object | No | `{"struct": "build"}` or `{"struct": "tunable"}` |
| `gui` | Inspector widget. | object | No | [Parameter gui](#parameter-gui) |

## 6. config_params

| Topic | Rule |
| :--- | :--- |
| Examples | `bypassMode`, `out_channels_list`, `output_dtype` |
| Relay | Not Relay arguments: no `relay_input_index` |
| Passing | The signal chain passes them by `parameter_name` into the call's attributes (`DictAttrs`); a list is stored as a space-separated string (`"3 5"`) |
| Type relation | Reads them there (`out_channels_list` sets each `split` output's width, `output_dtype` the dtype of `type_convert`'s output) |
| Codegen, planner, pyeval | Codegen and the memory planner can use them in formulas; pyeval gets them after the construction constants |
| Default | An unset one takes its `default` |
| `is_interleaved` | 1 interleaved, 0 planar; the usual config param of an operator supporting both layouts. A chain need not set it: json_to_relay takes it from the layout the node receives |

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `name` | Human-readable name. | string | Yes | `"Bypass Mode"` |
| `parameter_name` | Name in the GUI and chain; key in `DictAttrs`. | identifier | Yes | `"bypassMode"` |
| `dtype` | Value type. | string | Yes | Same values as in Section 5 |
| `shape_spec` | Length of a list-valued setting. | string | No | `"[num_outputs]"` |
| `default` | Value used when not supplied. | integer, number, string or array | Yes | `0`, `[1, 2]` |
| `enum` | Allowed values and labels. | object | No | `{"0": "Normal", "1": "Bypass"}` |
| `tunable` | As in Section 5. | object | No | |
| `ctor_field` | As in Section 5. | object | No | |
| `gui` | Inspector widget. | object | No | [Parameter gui](#parameter-gui) |

## 7. embedded_params

- Array values embedded in the model like CNN weights: filter coefficients, gains, channel maps.
- Each is a Relay argument (an array constant) at its `relay_input_index`.
- Codegen puts it in the coefficient memory section and passes its pointer as `<parameter_name>_ptr`.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `relay_input_index` | Position among the Relay arguments. | integer ≥ 0 | Yes | `1` |
| `name` | Human-readable name. | string | Yes | `"Gains"` |
| `parameter_name` | Identifier; the TISP struct field it sets. Pointer argument `<parameter_name>_ptr`. | identifier | Yes | `"pGains"` |
| `dtype` | Element type: fixed, copied from a port, or chosen by a scalar parameter. | string or object | Yes | A tensor dtype name (`float32` ... `uint64`); `"signal_inputs[0].dtype"` or `"signal_outputs[0].dtype"`; or `{"mode": "map", "specifier": "delayUnit", "dtype_map": {"0": "uint32", "1": "float32"}}` |
| `shape_spec` | Axis names of the array. | string | Yes | `"[num_channels]"`, `"[num_stages, 5]"` |
| `default` | Value used when not supplied, broadcast to `shape_spec`. | integer, number or array | Yes | `1.0` |
| `constraints` | Inclusive range for each element. | object | No | `{"min": 0, "max": 10}` |
| `enum` | Allowed element values and labels. | object | No | |
| `tunable` | As in Section 5. | object | No | |
| `derived_axes` | Axes of `shape_spec` given by a formula instead of the tensor's shape. The formula sees the evaluation context, `<parameter_name>_size` (element count) and `_ndim`. | object | No | `{"num_coeff_channels": "max(1, pCoeffs_size // filterSize)"}` (fir) |
| `allowed_axes` | Values a bound or derived axis may take (expressions over the bound sizes). Any other value raises `ERR_CSV_DIMENSION_MISMATCH`. | object | No | `{"num_coeff_channels": ["1", "num_channels"]}` (fir) |
| `kernel_layout` | Rewrite that turns the supplied array into the layout the kernel reads. | identifier | No | A name from `KERNEL_COEFF_LAYOUTS` (`tisp/common/descriptor_coeff_layout.py`), e.g. `"cascade_biquad_kernel"` |
| `ctor_field` | As in Section 5. | object | No | |
| `gui` | Inspector widget. | object | No | [Parameter gui](#parameter-gui) |

| `dtype` map form | Meaning |
| :--- | :--- |
| `specifier` | `parameter_name` of a scalar parameter with a fixed dtype (an enum such as `delayUnit`) |
| `dtype_map` | Non-empty; array dtype per value of the specifier, as string keys |
| Missing entry | A value without an entry is rejected at build time |
| Scalars | The scalar `dtype` of Sections 5 and 6 may also be such a map object |

### Parameter gui

- The `gui` object of a construction constant, config param or embedded param.
- `tooltip` is required.
- The widgets are listed [below](#available-ui-control-widgets-guiwidget).

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `tooltip` | Hover help text. | string | Yes | |
| `widget` | Inspector widget. `dropdown` requires the parameter to declare `enum`. The schema accepts any string; an unknown widget is shown as the usual one. | string | No | `dropdown`, `slider`, `text_input`, `table`, `checkbox`, `file_picker`, `vertical_slider`, `knob`, `xy_pad`, `polar_pad`, `toggle`, `radio`, `counter`, `level_meter` |
| `step` | Increment of a `slider`, `vertical_slider`, `knob`, `xy_pad`, `polar_pad` or `counter`. | number | No | `0.1` |
| `xy_pad` | `xy_pad`: the pad's name, the same on its two parameters. | string | No | `"balance_fade"` |
| `xy_axis` | `xy_pad`: the axis this parameter sets. | string | No | `"x"`, `"y"` |
| `xy_labels` | `xy_pad`: zone labels for the [min end, max end] of the axis. | array of 2 strings | No | `["LEFT", "RIGHT"]` |
| `xy_corners` | `xy_pad`, on the x parameter: corner boxes named from the `xy_labels` initials. Needs `xy_labels` on both axes. | boolean | No | `true` |
| `polar_targets` | `polar_pad`: snap targets on the ring, name to angle in degrees. | object | No | `{"C": 0, "FL": -30, "FR": 30}` |
| `placeholder` | Guidance text for an input widget. | string | No | `"Upload pCoeffs as a .csv file"` |
| `runtime_only` | Set on the running graph (`setParams`), not at compile time. | boolean | No | `false` (default) |
| `file_type` | File extension a `file_picker` accepts. | string | No | `"csv"`, `"bin"` |
| `precision` | Decimal places shown. | integer | No | `6` |
| `columns` | Column headings of a `table`. | array of string | No | `["b0", "b1", "b2", "a1", "a2"]` |
| `stageConfigs` | Per-stage design controls above a coefficient table. | array of objects | No | Parameter-like objects (`parameter_name`, `dtype`, `default`, ...) |
| `grouping` | Headings a staged table is grouped under. | object | No | `{"mainGroup": "Filter Coefficients", "stageGroup": "Stage"}` |
| `validate` | GUI-side checks on entered values. | array of objects | No | `{"constraints": {"min": 0}, "message": "Must be >= 0"}` |
| `conditional_disable` | Parameters to disable while this one has a given value. GUI only; the framework ignores it. | object or array of objects | No | `{"when_value": "1", "disable_params": ["pGains"]}` (`when_value`: integer, string or array of them) |

## 8. codegen_params

- Values codegen computes for the node that are not Relay arguments: a literal or a formula over the evaluation context (fir's `coeffPitchBytes = filterSize * dtype_size`), passed as a constructor argument or, with a `ctor_field`, as a struct field.
- The arguments of the [uniform constructor template](#uniform-constructor-template) (`inputs`, `outputs`, `states`, `scratch`, `scratch_bytes`, `build_params`, `tunable_params`, `node_name`, `node_id`, `error_ctx`) are not declared here; list them in `constructor_arg_order` and the framework resolves them.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `name` | Human-readable name. | string | Yes | `"Coefficient Pitch"` |
| `parameter_name` | The `constructor_arg_order` entry or struct field this value fills. | identifier | Yes | `"coeffPitchBytes"` |
| `description` | Free text. | string | Yes | |
| `value` | A literal or a formula. Required unless `source` is given. | integer, number, boolean or string | Conditional: yes unless `source` is given | `"filterSize * dtype_size"` |
| `source` | Instead of `value`, for a struct field with `ctor_field`: a value the framework fills. `dma_runtime` is the chain's shared `DMARuntime` (DelayDru's DRU channel). | string | No | `"dma_runtime"` |
| `type` | Render the value's truth as C++ `true`/`false`. | string | No | `"bool"` |
| `ctor_field` | The struct whose field (the `parameter_name`) this value sets. | object | No | As in Section 5 |

## 9. memory

- How the memory planner sizes and strides the operator's buffers.
- All five keys are required.
- Embedded params are not declared here; each is placed in the coefficient section, sized from its data.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `default_layout` | Layout assumed when the call has no `is_interleaved` value. | string | Yes | `"interleaved"` or `"planar"` |
| `input` | Input signal buffer. For several inputs, a list (2 or more) of buffers, one per input in order: entry k reads input k's shape as `dim0`/`dim1`, pitch key `in<k>_pitch_bytes`. | object, list, `"per_stream"` or `null` | Yes | [Buffer fields](#buffer-fields); `"per_stream"` or `null` on a variadic side |
| `output` | Output signal buffer. A list gives one per output: entry k reads `out_dim0`/`out_dim1`, pitch key `out<k>_pitch_bytes`. | as `input` | Yes | |
| `scratch` | The kernel's working buffer. | object or `null` | Yes | Buffer fields plus `description` and `ptr_key` (both required) |
| `persistent` | Buffers kept across invocations, keyed by name template. | object or `null` | Yes | `{"fir_{instance}_state": {...}}`; see [persistent](#persistent) |

### Buffer fields

- Formulas use positions, not axis names:
- `dim0`/`dim1` for the input and `out_dim0`/`out_dim1` for the output (interleaved:
- `dim0` is the samples, planar: the channels).
- The channel count is `(dim1 if is_interleaved else dim0)`.

| Need | How to write it |
| :--- | :--- |
| Pad to whole vector fetches | `align_up(dim0, vec_ele_count) * dim1 * dtype_size` (mat_trans) |
| Align a row stride | `align_up(dim1 * dtype_size, soc_alignment)` |
| Circular buffer (C7x streaming-engine addressing) | `max(soc_circular_alignment, pow2_ceil(bytes))` (delay_n_channel) |
| SoC alignment values | Never write them as numbers; use `soc_alignment` and `soc_circular_alignment` (from `tisp/common/descriptor_soc.py`). A schema test rejects hard-coded ones |
| Size by layout | `... if is_interleaved else ...` (router) |
| Keep the input's row stride in an output pitch | `input_pitch` (router) |

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `size_formula` | Size in bytes. | formula | Yes | `"dim0 * dim1 * dtype_size"` |
| `pitch_key` | Constructor argument receiving the planned row stride. Input and output only; needs `pitch_formula`. | identifier | No | `"in_pitch_bytes"` |
| `pitch_formula` | Row stride in bytes, used when the producer has not planned one. Input and output only; needs `pitch_key`. | formula | No | `"dim1 * dtype_size"` |
| `description` | Scratch only. | string | Yes | |
| `ptr_key` | Scratch only: constructor argument receiving the pointer. | identifier | Yes | `"scratch_ptr"` |

### persistent

Each entry is keyed by a name template such as `"fir_{instance}_state"`; its pointer argument is the suffix plus `_ptr` (`state_ptr`).

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `size_formula` | Size in bytes; for a state, `rows * row_length * dtype_size`. | formula | Yes | `"dim0 * (dim1 + filterSize - 1) * dtype_size"` |
| `description` | Free text. | string | Yes | |
| `alignment_formula` | Byte alignment when it exceeds the SoC default. | formula | No | `"max(soc_circular_alignment, pow2_ceil(bytes))"` |
| `pitch_formula` | State row pitch in bytes when rows are padded; default is row length times `dtype_size`. `pitch * rows` must fit in `size_formula`. | formula | No | |
| `residence` | `"ddr"` keeps the buffer permanently outside L2 (a DelayDru ring), addressed through `<BUFFER>_ADDR`. | string | No | `"l2"` (default), `"ddr"` |
| `clear_on_reset` | Whether the node's reset (also on leaving bypass) zeroes the buffer. `true` for history (delay lines, filter state); `false` for values computed from parameters and kept (`balance_fader`'s gains). The signal chain generator counts only buffers the reset clears as state. | boolean | No | `true` (default) |

| Topic | Rule |
| :--- | :--- |
| States | A node whose constructor takes `state_bufdescs` gets every persistent buffer as a state in `pStates`, in declaration order |
| Row length | The factor before the trailing `* dtype_size` (the `TISP_BufDesc2D` width) |
| Rows | The factors before it (height; 1 if none): `dim0 * (dim1 + filterSize - 1) * dtype_size` is `dim0` rows of `dim1 + filterSize - 1` elements (fir) |
| Other forms | A conditional size takes the shape of its branches; any other form is one row of size / `dtype_size` elements |
| Older constructor | A node with an older constructor (delay_n_channel) takes the buffer as a plain pointer instead |

Formulas are Python expressions over these names:

| Name | Meaning |
| :--- | :--- |
| `dim0`, `dim1`, `out_dim0`, `out_dim1` | Input and output dimensions |
| `dtype_size`, `out_dtype_size`, `input_dtype`, `output_dtype` | Dtype sizes and names |
| `soc_alignment`, `soc_circular_alignment` | 32 bytes and 512 bytes today |
| `vec_size_bytes`, `vec_ele_count` | Vector fetch size; elements per fetch (doubled for `float32`/`float64`) |
| `is_interleaved` | 1 or 0 |
| `input_pitch` | Output pitch only |
| `num_inputs`, `num_outputs` | Port counts |
| Axis names | The input `shape_spec` axis names; embedded-param axis names (`derived_axes` included) |
| Parameters | Every `parameter_name`; `<parameter_name>_ndim` / `<parameter_name>_size` |
| Functions | `max`, `min`, `align_up(n, a)`, `pow2_ceil(n)` |

## 10. tvm

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `op_name` | Relay op name, always `tisp_` + `name`. | string | Yes | `"tisp_gain_nch"` |
| `pattern` | Relay op pattern. | string | Yes | `"OPAQUE"`, `"ELEMWISE"`, `"BROADCAST"` (all current operators use `OPAQUE`) |
| `pyeval` | The reference model. When present, the pyeval strategy is registered (`tisp/register_ops/pyeval.py`); omit it when the kernel has no Python model (the operator is then not used in generated chains). | object | No | [pyeval](#pyeval) |

### pyeval

- The pyeval reference is the TISP SDK's Python model of the kernel (`tisp/test/TISP_idat_gen`); no Python file is written per operator.
- Give either `model` or `run`, not both.

```json
"pyeval": { "model": "DSPLIB.TISP_fir.fir.FIR" }
```

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `model` | Dotted path of the model class under `tisp/test/TISP_idat_gen`: module, then class. | string | Conditional: this or `run` | `"AUDIOLIB.TISP_gainNCh.gainNCh.GainNCh"` |
| `args` | With `model`: constructor arguments whose name or value differs from the descriptor's, name to expression. Expressions see the names listed below. | object | No | `{"pDelaySize": "pDelaySamples", "mode": "1"}` |

| Step | Action |
| :--- | :--- |
| 1 | On the node's first frame the model is built with keyword arguments (see below) |
| 2 | Every frame the output is `model.exec(*inputs)`: one array, or a list for several outputs |
| 3 | The model object is the node's state; rebuilt when the node's dtype, layout, shape or a parameter changes |

Build arguments, in order (a later source wins a name clash):

| Source | Arguments |
| :--- | :--- |
| Axis names | Output 0's and input 0's |
| Parameters | Every parameter by `parameter_name` (embedded params as numpy arrays in their dtype, constants and config params as numbers, enums as their integer key) |
| Other | `in_dtype`, `out_dtype` (numpy names), `is_interleaved` (bool) |
| `args` | The descriptor's `args` |

Only names the constructor takes are passed (unless it has `**kwargs`).

| Topic | Rule |
| :--- | :--- |
| Bypass | When `bypassMode` is set the output is the input, while `exec` still runs so the state keeps tracking the signal |
| `delay_dru` | Shares the delayNChannel model and renames its arguments with `args` (`{"pDelaySize": "pDelaySamples", "mode": "1"}`) |

#### Without a model class

- A model that does not follow that interface is called by a few lines, the way the SDK's `gen_data.py` calls it.
- These fields cannot be combined with `model`.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `import` | Module, or list of modules, whose names the lines call; same as `test.sdk_cases.import`. `tisp/test/TISP_idat_gen` is always importable (`AUDIOLIB.TISP_<node>`, `DSPLIB.TISP_<node>`, `FFTLIB.TISP_<node>`); use it. The SDK `source` tree is on `sys.path` only under pytest. | string or array | No | `"DSPLIB.TISP_fir.fir"` |
| `state` | For a stateful kernel: an expression, or lines that set `state`, run once on the first frame. Kept across frames; rebuilt when dtype, layout, shape or a parameter changes. | string or array | No | `"MyModel(num_channels, filterSize)"` |
| `run` | Python line or lines run in order, each one assignment or call. | string or array | Yes | `"y = gain(x, pGains)"` |
| `output` | Expression giving the output; a list for several outputs. | string | No | default `"y"` |

Bypass works as with `model`. The lines (and `args` expressions) see:

| Name | Value |
| :--- | :--- |
| `x`, `inputs` | Input 0, and every signal input (numpy arrays; a variadic port gives one per stream) |
| `outputs` | The output tensors (for their `.shape`) |
| `in_dtype`, `out_dtype`, `is_interleaved` | `"float32"`, ...; the node's layout |
| input 0's axis names | `num_channels`, `num_samples`, `rows`, `fft_size`, ... |
| every `parameter_name` | Embedded params as numpy arrays, constants and config params as numbers |
| `state` | The node's state (with `state`) |
| `interleaved_to_planar(a)`, `planar_to_interleaved(a)` | Convert an array to `[channels, samples]` and back (aliases `to_planar`, `from_planar`) |
| `enum_label(parameter_name, value)` | The enum label of a value, e.g. `"LINEAR"` |
| `np`, `cpp_type`, `tisp_root` | numpy; `"float32"` to `"float"`; the SDK's `tisp` tree |

```json
"pyeval": {
  "import": "AUDIOLIB.TISP_myKernel.myKernel",
  "state": "MyKernel(cpp_type(in_dtype), num_samples, num_channels, pCoeffs.reshape(num_channels, -1))",
  "run": "y = state.exec(x)"
}
```

## 11. codegen

The C++ constructor call emitted for each node. Each name in `constructor_arg_order` must resolve to something the descriptor declares.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `tisp_class_full` | Fully qualified C++ class, as in the SDK header. | string | Yes | `"TISP::AUDIOLIB::GainNCh"`, `"TISP::FFTLIB::RFFT1dBatched"`, `"TISP::misc::DelayDru"`; custom: `"TISP::CUSTOM::<Class>"` |
| `template_from` | C++ template arguments, as `+`-joined port dtypes. | string | Yes | `"signal_inputs[0].dtype"`, `"signal_inputs[0].dtype + signal_outputs[0].dtype"` |
| `config_templated` | True when the SDK's `<Class>Config` is itself a template, so the build struct is emitted as `<Class>Config<T>` (the node's full template list when a field follows another input or an output). | boolean | No | default `false` |
| `constructor_arg_order` | Positional constructor arguments, by name: a port pointer (`<port>_ptr`, `<port>_ptrs`), an embedded param pointer (`<parameter_name>_ptr`), a persistent or scratch pointer, a `pitch_key`, or a `parameter_name`. | array of identifiers | Yes | `["input_ptr", "output_ptr", "width", "node_name", "node_id", "error_ctx"]` |

### Uniform constructor template

Ported SDK nodes share one constructor:

```cpp
Node(const TISP_BufDescList* pInputs, const TISP_BufDescList* pOutputs,
     const TISP_BufDescList* pStates, void* pScratch, size_t scratchBytes,
     const <Node>Config* pConfig, const <Node>TunableParams<T>* pDefaultTunableParams,
     const char* nodeName, uint32_t nodeId, ErrorCtxt& errorCtx);
```

| Topic | Rule |
| :--- | :--- |
| Arguments taken | Only what it uses: no `pStates` without states, no scratch arguments without scratch, no `pConfig`/`pDefaultTunableParams` without build or runtime parameters; `nodeName`, `nodeId`, `errorCtx` always |
| `constructor_arg_order` | Lists the names `inputs`, `outputs`, `states`, `scratch`, `scratch_bytes`, `build_params`, `tunable_params`, `node_name`, `node_id`, `error_ctx` it takes, in that order, and declares nothing else for them |
| Example | gain_nch: `["inputs", "outputs", "tunable_params", "node_name", "node_id", "error_ctx"]` |
| Buffer descriptors | Each signal stream becomes a `TISP_BufDesc2D` `{pBuf, dataType, width, height, pitchBytes, isInterleave}`: `width`/`height` are the tensor's raw `dim1`/`dim0`, `pitchBytes` the planned row pitch, `isInterleave` the node's layout (its `is_interleaved` config param, else its only supported layout, else `memory.default_layout`). A variadic port gives one entry per stream. States are the `memory.persistent` entries, shaped as described under [persistent](#persistent) |
| Parameter structs | `<tisp_class_full>Config` (`...Config<T>` when `config_templated`) and `<tisp_class_full>TunableParams<T>`. Every parameter with a `ctor_field` sets the struct field named by its `parameter_name`: an embedded param its pointer, a constant, config param or `codegen_param` its value. A struct with no tagged fields is not passed |
| Constants | A construction constant must still reach the constructor: through its `ctor_field`, or by being named in a signal port's `shape_spec` |
| Example (`gain_nch`) | `pGains` and `bypassMode` each have `"ctor_field": {"struct": "tunable"}` and set `GainNChTunableParams<T>::pGains` and `::bypassMode` |

## 12. gui

- How the operator appears in the GUI node library.
- Ports and parameters have their own `gui` objects (Sections 2, 3 and [Parameter gui](#parameter-gui)).
- The schema accepts any string for the first three fields; the values below are the known ones.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `group` | Palette group. | string | No | In use: `"Gains and Levels"`, `"Filters"`, `"Signal Routing"`, `"Delays"`, `"Transforms"`, `"Dynamics"`, `"Matrix Operations"`, `"Utilities"`, `"Math"`, `"Logic"`, `"Multirate"`, `"Statistics"`, `"Sources"` |
| `shapeWidget` | Block shape on the canvas. | string | No | `"square"`, `"mediumSquare"`, `"largeSquare"`, `"triangle"`, `"circle"`, `"multiplexer"`, `"demultiplexer"`, `"router"`, `"buffer"`, `"and"`, `"or"`, `"xor"`, `"nand"`, `"nor"`, `"not"`, `"xnor"` and the circuit shapes of the GUI (`"resistor"`, `"capacitor"`, `"diode"`, `"npnTransistor"`, `"oscillator"`, ...) |
| `iconWidget` | Icon drawn on the block; empty for none. | string | No | `"image"`, `"sineWave"`, `"squareWave"`, `"sawToothWave"`, `"plusMinusHorizontal"`, `"plusMinusVertical"`, `"arrowRight"`, `"gain"`, `"mute"`, `"merge"`, `"split"`, `"convert"`, `"spectrum"`, `"transpose"`, `"hwIn"`, `"hwOut"`, `"fourArrowOut"`, `"muteSpeaker"`, `"muxSelect"`, `"demuxSelect"`, `"delayUnit"`, `"gainTrim"`, `"limiter"`, `"balanceFader"`, `""` |
| `iconFile` | Custom icon file when `iconWidget` is `"image"`. | string | No | `"icon.png"` |
| `tooltip` | Hover description of the node. | string | No | |

---

## 13. test

- Test metadata; the compiler does not read it, and the whole block is optional.
- By convention every descriptor has `sdk_cases` (unless it is a `custom` operator with no SDK case table), `tolerance` and `signal_chain`.
- The onboarding test (`test/unit/test_operator_onboarding.py`) needs nothing here: it sizes its one-node chain from the parameter defaults, 8 channels and 256 samples.

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `sdk_cases` | The operator's unit-test cases from the TISP SDK case table, run through the full pipeline (pyeval, C++ codegen, build, execute, validate) by `test/unit/test_operator_cases.py`. Without it the operator has no SDK-case test. | object | No | [sdk_cases](#sdk_cases) |
| `tolerance` | How far the C kernel may differ from its Python reference in a generated signal chain (integer I/O). A missing block or key takes the default. Not the `tolerance` of an `sdk_cases` `config`. | object | No | See below |
| `tolerance.lsb` | Per-element tolerance in LSB. `0` means the kernel and reference compute the same way; set it for kernels that are not bit-exact (filters, FFTs). | number ≥ 0 | No | default `0` |
| `tolerance.scale_param` | A scalar parameter counting the operator's chained recursive sections; the node's tolerance is `lsb` × √(its value). | string or `null` | No | `"numStages"` (cascade_biquad), default `null` |
| `signal_chain` | What the generator cannot read from the rest of the descriptor. Without it (or without `tvm.pyeval`) the operator is not used in generated chains. | object | No | See below and [signal_chain](#signal_chain) |
| `signal_chain.category` | The operator's one role in chains. `standard`: normal processing. `dtype_converter`: output dtype set by a parameter, values kept (`type_convert`). `shape_converter`: output axes are the input axes reversed (`mat_trans`). `spectrum`: FFT or spectral-domain operator. `logic_mask`: logic or mask operator (threshold detector, comparator, bit-field, gate, `conditional_replace`), placed only by the `logic_masks` profile. | string | No | `"standard"` (default), `"dtype_converter"`, `"shape_converter"`, `"spectrum"`, `"logic_mask"` |
| `signal_chain.spectrum_role` | Only for `spectrum`, and required there: forward FFT, inverse FFT, or an operator inside the spectral domain. | string | Conditional: yes for `spectrum` | `"enter"`, `"exit"`, `"process"` |
| `signal_chain.conversions` | Only for `dtype_converter`: supported dtype pairs, input dtype to output dtypes. Each dtype must be in the first input's `supported_dtypes`, and no dtype converts to itself. Absent: all pairs. Float to int16/int8 (narrowing) pairs are never generated. | object | No | `{"int16": ["float32", "float64"]}` |
| `signal_chain.ranges` | Test value rules per parameter (see [signal_chain](#signal_chain)). | object | No | `{}` when none |
| `signal_chain.stateful` | Declares that the output depends on earlier frames; used as-is. Undeclared, the generator measures it (see Traits). | boolean | No | `true` |
| `signal_chain.dru_offloaded` | `true` when the planner moves the operator's state to DRU rings (`delay_n_channel`). | boolean | No | omit when `false` |
| `signal_chain.internal` | A compiler rewrite inserts the operator itself (`delay_dru`); the generator never places it. | boolean | No | `true` |
| `signal_chain.input_range` | Valid audio input range. | object | No | `{"min": -1.0, "max": 1.0, "exclude_zero": false}` |
| `signal_chain.max_channels` | Largest channel count the generator feeds each input (a kernel limit, e.g. `router` 32, `delay_n_channel` 64). | integer ≥ 1 | No | `32` |

### Choosing a tolerance

- The tolerance covers the difference between two correct implementations: the C kernel (float32, SIMD, fused operations, fast `sqrt`/`exp`) and the Python reference (NumPy, sometimes float64).
- It is not a margin for kernel bugs.

| The kernel... | `lsb` | Examples |
|:--|:--|:--|
| only moves, copies or reorders samples | `0` | `concat`, `split`, `router`, `mat_trans`, delays |
| does one simple operation per sample | `0` | `gain_nch`, `type_convert` |
| sums or multiplies many terms (feed-forward) | `4` | `fir`, `envelope_detector`, `agc` |
| repeats a recursive section | `4` per section, with `scale_param` | `cascade_biquad` (`numStages`): `4 × √numStages` |
| runs a multi-stage transform | `8` | `rfft1dBatched`, `ifftr1dBatched` |

| Step | Action |
| :--- | :--- |
| 1 | Pick the starting value from the table, and set `scale_param` if the kernel repeats a section a parameter counts |
| 2 | Run the operator alone on its SDK cases: `pytest -T unit -O <name> -m "he and <soc>"` |
| 3 | Compare the kernel output with the reference output on the integer cases and take the largest difference in LSB. Use that value plus a small margin (round up, e.g. 3 → 4) |
| 4 | If the largest difference is 0 on every case, keep `lsb: 0` |
| 5 | If the difference is large (tens of LSB or more) or SNR is below 90 dB, the kernel or the reference is wrong: fix it, do not raise `lsb` |

| Topic | Rule |
| :--- | :--- |
| Node tolerance | `lsb` (times √`scale_param`) |
| Chain tolerance | Root-sum-square over the nodes on the path, never below the largest, rounded up |
| SNR gate | Separately, every channel must reach 90 dB SNR; never relaxed |
| `lsb: 0` | Does not prove the kernel is bit-exact. Stateful float operators (smoothing, ramps, envelopes) can differ by a rounding step even at `0`; the generator treats them as inexact and never puts `floor`/`ceil`/`round` after them |
| Weak kernels | Do not raise `lsb` to hide a numerically weak kernel; fix the kernel |

### sdk_cases

- Every row of the case table that `where` keeps is a case, and all run by default.
- To run some, give IDs to pytest `--op`:
- `--op fir:5`, `--op fir:1-5`, `--op fir:1,5,10-20`, `--op fir:1-5,limiter:68-73`; `-k` also works on test IDs (`fir-ID5`).

| Field | Description | Type | Required | Values/Example |
| :--- | :--- | :--- | :--- | :--- |
| `csv` | The SDK case table, relative to `packages/mcu_plus_sdk/source/tisp`. | string | Yes | `"test/TISP_idat_gen/AUDIOLIB/TISP_gainNCh/test_cases_list.csv"` |
| `where` | Rarely needed. An expression over the row's columns, `soc` and `platform` (`PC`, `EVM_BUILD`, `EVM`) that keeps only some rows: rows a codegen-set parameter rules out, or rows the SDK runs only on some targets. | string | No | `"enableMMA == 0 and enableQ == 0"` |
| `import` | Module, or list of modules, whose names the `config` expressions call (the SDK's own Python, e.g. a coefficient generator). | string or array | No | `"DSPLIB.TISP_cascadeBiquad.cascadeBiquad"` |
| `config` | The case: expressions over the row's columns, evaluated in order, each seeing those before it. `case_id` is required (the row's ID column; the test ID is `<name>-ID<n>`). Other keys: an input axis name, a `parameter_name`, `dtype` (input dtype), `output_dtype`, `num_blocks` (frames), `tolerance`, `snr_db` (minimum per-channel SNR, default 90; `0` leaves `tolerance` as the only check), `input` (the input signal, for kernels needing structured input), or a `_`-prefixed scratch name. | object | Yes | `{"case_id": "ID", "dtype": "sdk_dtype(dType)", "num_channels": "inChannels", "num_samples": "inSamples", "num_blocks": "numBlocks"}` |

| Topic | Rule |
| :--- | :--- |
| Cells | Parsed: numbers as numbers, `TRUE`/`FALSE` as `1`/`0`, `[1,2]` and `1,0,1` as lists. Non-identifier characters in a column name become `_` |
| Expression names | The imported modules' names, `np`, `rng` (seeded by the case ID), `case_seed`, `sdk_row` (the row as strings), `sdk_dtype(name)` (`int16_t` to `int16`), `enum_value(parameter_name, label)`, `sdk_json(file)` (a JSON file beside the CSV) |
| Constants and config params | One that `config` does not give takes the row's column of the same name if there is one (enum labels converted to keys); `num_blocks` takes `numBlocks`. Give the key in `config` when the column has another name or needs converting |
| Embedded params and input | An embedded param that `config` does not give is drawn at random within its `constraints` (an enum: one of its values; an integer array without constraints: its `default`); the input is random unless `config` gives `input`. Both are seeded by the case ID, so cases are reproducible |

### signal_chain

- The generator (`tools/signal_chain_generator`) names no operator: where an operator may be placed, which tests it gets and which values it takes come from the descriptor.
- Every key has a default, so a new operator needs nothing here except optional `ranges` and `tolerance`.

**Traits.** Profiles choose operators by traits, roles and layouts, never by name.

| Trait | Source | Meaning |
| :--- | :--- | :--- |
| `coefficient_heavy` | Descriptor | An embedded param has a 2-D `shape_spec` |
| `channel_mutator` | Descriptor | The output channel count is a parameter (router's `num_out_channels`) |
| `stateful` | Declared, else descriptor, else measured | `test.signal_chain.stateful` (used as-is), else a `memory.persistent` buffer with `clear_on_reset` not `false`, else measured on the reference (state kept in the kernel object, e.g. `mute_nch`'s fade) |
| `nonlinear` | Measured | Decides which operators may follow which |
| `discontinuous` | Measured | Output jumps for a one-step input change |
| `integral_output` | Measured | A floor, ceil or round; makes a stateless op an exact helper op |
| `sign_only` | Measured | Output is the input or its negation; makes a stateless op an exact helper op |
| `sample_mover` | Measured | Only moves samples |

Exact helper ops are not logic mask ops: they keep their own category, and the logic_masks profile only borrows them to build an exact comparator input (for example `x` against `abs(x)`). Logic mask ops come from `category: "logic_mask"` only.

| Topic | Rule |
| :--- | :--- |
| Measured traits | Measured on the pyeval reference over the SDK cases (`tools/signal_chain_generator/descriptors/measured.py`); not declarable. They decide which operators may follow which, for example a float-to-int conversion after a rounding one |
| Channel limit | A per-channel enum parameter whose SDK values are all distinct limits the channel count to the enum's size (`balance_fader`) |
| Narrowing | Float to int16/int8 conversions are never generated |

**Ranges** (`test.signal_chain.ranges.<parameter_name>`).

- Each rule names a **`generator`** (a function in `tools/signal_chain_generator/descriptors/value_generators.py`) plus that function's arguments.
- A parameter without a rule takes values from the SDK case table (`test.sdk_cases`), else from its `enum`, `min`/`max` or `default`; the `bounds` profile ignores the SDK table and uses the descriptor limits.
- A rule with an unknown generator or a missing or unknown key stops the run naming the descriptor and parameter.

| `generator` | Arguments | Meaning | Example |
| :--- | :--- | :--- | :--- |
| `range` | `min`, `max`; optional `step`, `where` | Uniform in `[min, max]` (integers for an integer parameter), or `min`, `min + step`, ... up to `max`. Bounds may be numbers or expressions of other parameters, `num_channels`, `num_samples`. `where` filters candidate values. Use it when the descriptor range is too wide for long chains or has no maximum. | `{"generator": "range", "min": 1, "max": "num_channels"}` |
| `choices` | `choices`; optional `where` | One value drawn with equal probability (a list, or an expression returning one). | `{"generator": "choices", "choices": [8000, 48000]}` |
| `fixed` | `value` | Always that value, unless a test case sets the parameter. | `{"generator": "fixed", "value": 1}` |
| `operator_specific` | `function`, then its keys | Math for one operator, from `operator_value_generators.py`. Function `peaking_eq` (`max_cut_db`, `q`: [lo, hi], `freq`: [lo, hi] of Nyquist): biquad cut sections that never exceed 0 dB; use `q` moderate and `freq` away from 0, since poles near the unit circle multiply the kernel/reference difference. Function `windowed_lowpass` (`cutoff`: [lo, hi] of Nyquist): lowpass taps per row, unity at DC. | `{"generator": "operator_specific", "function": "peaking_eq", "max_cut_db": 12, "q": [0.5, 1.0], "freq": [0.1, 0.9]}` |
| `sdk_cases` | none | The SDK case values (what a parameter without a rule gets); write it only to carry `dims`. | `{"generator": "sdk_cases", "dims": {"axis": {"choices": [1, "num_channels"]}}}` |

| Topic | Rule |
| :--- | :--- |
| Generator-applied | `bounds`, `partition` and `distinct` are applied by the generator itself and are rejected in a rule |
| Modifier `max` | Upper bound on the value in every profile, the boundary profile included; for `range` it is the top of the range, e.g. `"max": "num_channels"` |
| Modifier `dims` | Choices for a shape dimension that is not a parameter, e.g. `{"num_coeff_channels": {"choices": [1, "num_channels"]}}`. Both modifiers work on any rule |
| Adding a generator | One function decorated `@value_generator("<name>", needs=(...), optional=(...))` in `value_generators.py` (or `operator_value_generators.py`); then name it in a descriptor. No schema edit is needed |
| Function arguments | A request `req`: `req.rule`, `req.shape`, `req.dims`, `req.rng` (the only randomness), helpers `req.fill`, `req.evaluate`, `req.cap` |
| `sampled=True` | Marks a generator whose range the boundary profile replaces with the descriptor's `min`/`max` |

**Writing value rules for a new operator.** Without a rule a parameter gets its descriptor's `enum` or `min`/`max`, which is right for an operator alone and often wrong for one of 20 to 100 nodes in a chain.

| Step | Action |
| :--- | :--- |
| 1 | Decide per parameter, using the table below |
| 2 | Leave the signal level to the generator. Every channel is compared with the reference at 90 dB SNR relative to its own energy, so a channel 60 dB down fails although every sample is close. A float range spanning 100x or more is drawn log-uniformly within one decade of its `default`; gains, thresholds, fades and pans need no rule. With `-G level-check` the generator also redraws chains whose output is silent or below -30 dBFS. Filters should have a unity passband |
| 3 | Keep numerics well conditioned. Recursive filters with poles near the unit circle multiply the float32 difference between kernel and reference (10x on a 100-section biquad cascade); keep poles at radius of about 0.85 or less. Give `tolerance.lsb` for one section and `tolerance.scale_param` for the section-count parameter |
| 4 | Stress profiles (100+ nodes) repeat an operator many times; if a value that is fine once goes wrong when repeated, narrow the rule (gains `[0.8, 1.25]`, no mutes) |
| 5 | Boundary profiles ignore `range` and `choices` and use the descriptor's `min`/`max` and `enum`, so narrowing a rule never removes limit tests |
| 6 | Check in context: `pytest test/signal_chains/json_signal_chains/test_generated_signal_chains.py -m "he and <soc>" --chain generated --op <name>` generates and runs the operator's chains; `pytest -T unit -O <name> -m "he and <soc>"` runs it alone on its SDK cases |

Rule per parameter (step 1):

| The parameter | Rule |
| :--- | :--- |
| an enum or flag, every value worth testing | none |
| a range that stays sensible in a chain | none |
| a range with no practical maximum (a size, a count) | `range` with a narrower interval |
| a few values the kernel treats differently (sampling rates) | `choices` |
| must stay at one value | `fixed` |
| structured data (coefficients, channel maps, partitions) | `operator_specific`, or a new generator |

| Topic | Rule |
| :--- | :--- |
| Example (`gain_nch`) | `pGains` has `min` 0.01 and `max` 1000 and no rule, so it is drawn log-uniformly in [0.1, 10] around its default 1. `is_interleaved` and `bypassMode` are enums the generator sets itself |
| Convention | Write `tolerance` with `lsb` then `scale_param`, and `signal_chain` with `category`, `ranges` and `stateful`, even when they hold the defaults |
| Plain operator | Keeps the defaults (`0`, `null`, `"standard"`, `{}`, `false`) |
| Generator use | [signal_chain_suite_design.md](signal_chain_test_automation/signal_chain_suite_design.md) section 4.1 |

---

## Available UI Control Widgets (`gui.widget`)

| Widget Type | Required Accompanying Fields | Optional GUI Fields | Best Used For |
| :--- | :--- | :--- | :--- |
| `text_input` | `dtype`, `default` | `placeholder` | Numerical or text scalar inputs (stage count, sampling rate). |
| `slider` | `dtype`, `default`, `constraints.min`, `constraints.max` | `step`, `precision` | Continuous scalar controls (balance, master gain). |
| `dropdown` | `enum` | `runtime_only`, `conditional_disable` | Single-selection modes (filter topology, bypass). |
| `checkbox` | `dtype`, `default` | | Per-channel on/off flags (mute). |
| `table` | `shape_spec` | `columns`, `precision`, `stageConfigs`, `grouping`, `validate` | Arrays and coefficient matrices (gains, biquad stages). |
| `file_picker` | `file_type` (`"csv"` or `"bin"`) | `placeholder` | External array imports (FIR taps from a CSV). |
| `vertical_slider` | `dtype`, `default`, `constraints.min`, `constraints.max` | `step`, `precision` | Per-channel gains; an array shows one slider per element. |
| `knob` | `dtype`, `default`, `constraints.min`, `constraints.max` | `step`, `precision` | Rotary gain or level; an array shows one knob per element. |
| `xy_pad` | `dtype`, `default`, `constraints.min`, `constraints.max`, `xy_pad`, `xy_axis` (on two single-value params: one `"x"`, one `"y"`) | `xy_labels`, `xy_corners` (x param), `step`, `precision` | Two params set from one pad (balance / fade). An incomplete pair is shown as number boxes. |
| `polar_pad` | `dtype`, `default`, `constraints.min`, `constraints.max` (degrees, at most 360 apart) | `polar_targets`, `step`, `precision` | A single angle: 0 at the top, positive clockwise (source azimuth). |
| `toggle` | `dtype`, `default`, `enum` (exactly two number entries; the higher is "on") | | On/off switch; an array shows one toggle per element. Otherwise shown as a dropdown. |
| `radio` | `dtype`, `default`, `enum` (any entries) | | One radio button per enum entry; an array shows one row per element. |
| `counter` | `dtype`, `default`, `constraints.min`, `constraints.max` | `step` (default 1 for integers, 0.1 for floats), `precision` | Number box between - and + buttons (number of stages). |
| `level_meter` | `dtype`, `default`, `constraints.min`, `constraints.max` (the meter's scale, e.g. -60 to 0 dBFS) | `precision` | Read-only bar meter, never sent to the device; one per array element. |

`tooltip` is required in every parameter `gui` object, so it is not repeated above.
