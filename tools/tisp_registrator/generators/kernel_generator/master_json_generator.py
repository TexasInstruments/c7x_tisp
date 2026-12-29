"""The draft master JSON of an Operator Spec, and the Operator Spec back from a master JSON.

  - build(): the draft master JSON (operator descriptor), which tisp registers once it is installed in
    jsons/;
  - intake_from_master() / import_problems(): the Operator Spec back from a master JSON (the form's Import
    Master JSON);
  - pending_schema_items(): the schema items a draft still has to complete.

The Operator Spec itself, its checks and the helpers shared with the TISP node generator are in spec/model.py.
This module imports only that (and spec/vocabulary.py): operator_generator.py is the entry point that runs it.
"""

import copy
import json
import re
from typing import List

from descriptors.descriptor_dtype import (
    embedded_port_cpp_name, output_port_dtypes, param_generation_dtype, port_dtype_ref, template_input_index,
    template_input_indices,
)

from descriptors.descriptor_access import is_inplace
from spec.vocabulary import library_rule, LIBRARY_GUI_GROUPS, NODE_SHAPES, PORT_SHAPES
from spec.model import (
    array_dtype, array_shape, ARRAY_WIDGETS, CUSTOM_LIBRARY, axes_to_dims, BYPASS_PARAM, bypass_param, check, CHOICE_WIDGETS,
    circular_trees, config_templated, CONSTRUCTOR_ARGS, count_constant, CustomOperator, DEFAULT_AXES, op_allowed, op_derived,
    DEVICES, dtype_plan, DTYPE_TABLES, existing_descriptors, fixed_port_dtype, formula_names, has_handle, IDENTIFIER,
    identity_dtype_map, INPUT_DTYPE, input_root, IntakeError, is_literal_axis, is_number, is_standard_pitch,
    is_standard_size, is_template_type, LAYOUT_LABELS, LAYOUT_PARAM, layout_required, LAYOUTS, node_build_params,
    NODE_ICON, node_shape, out_dtype_default, out_dtype_labels, out_dtype_of, out_dtype_plan, out_dtype_ports,
    out_extra_templates, out_fixed_dtype, out_typed_port, OUTPUT_DTYPE, param_description, PARAM_TYPES, parse_formula,
    per_layout, PORT_DTYPES, same_as_input_index, scalar_dtype, SCHEMA_PATH, SDK_CASES_FIELDS, shape_spec,
    SIGNAL_CHAIN_ORDER, split_axes, State, state_formulas, STEP_WIDGETS, STREAM_AXES, stream_list_param, STRING_TYPE,
    template_inputs, template_output_only, tisp_class_full, TOLERANCE_DEFAULTS, unparse_formula, UNSIGNED_DTYPES,
    valid_dtype_input, variadic_count_name, VARIADIC_LISTS, variadic_sides, variadic_spec,
)

# Intake widget -> the gui.widget the signal-chain GUI reads (jsons/*.json).
GUI_WIDGETS = {"slider": "slider", "dropdown": "dropdown", "text_input": "text_input", "textbox": "text_input", "number": "text_input",
               "checkbox": "checkbox", "table": "table", "file_picker": "file_picker",
               **{w: w for w in ("vertical_slider", "knob", "xy_pad", "polar_pad", "toggle", "radio", "counter",
                                 "level_meter")}}


def _map_leaves(v, fn):
    return [_map_leaves(e, fn) for e in v] if isinstance(v, list) else fn(v)


def _default(p):
    """The default value in its master JSON form: floats as floats, bool as 0/1. A file_picker
    array may have none (its values come from a .csv file): 0, as the schema needs a default."""
    if p.value is None:
        return 0.0 if p.type in ("float", "double") or is_template_type(p.type) else 0
    if p.type == "bool":
        return int(p.value)
    if p.type in ("float", "double") or is_template_type(p.type):
        return _map_leaves(p.value, float) if isinstance(p.value, list) else float(p.value)
    return p.value


def _display_name(p):
    """The master JSON name of parameter p: its display name, else its parameter name."""
    return (p.display_name or "").strip() or p.name


LAYOUT_TEXT = "0 = planar [channels, samples], 1 = interleaved [samples, channels]."


def _layout_param(spec):
    """The is_interleaved config param, from its one canonical template: the labels, type and widget are
    fixed; spec may set the default (0 or 1) and its tooltip."""
    spec = spec or {}
    tooltip = str(spec.get("tooltip") or "").strip() or LAYOUT_TEXT
    return {"name": "Interleaved Layout", "parameter_name": LAYOUT_PARAM,
            "dtype": "int32", "default": spec.get("default", 1), "enum": dict(LAYOUT_LABELS),
            "gui": {"widget": "dropdown", "tooltip": tooltip}}


def _scalar_entry(p, op=None, with_constraints=True):
    """Common fields of a scalar parameter entry. A config_param (runtime scalar) takes no
    constraints in the schema; the node checks its range in the constructor and setParams."""
    entry = {"name": _display_name(p), "parameter_name": p.name,
             "dtype": scalar_dtype(p, op),
             "default": _default(p)}
    if p.choices:
        entry["enum"] = _enum(p)
    elif p.type == "bool":
        entry["enum"] = {"0": "false", "1": "true"}
    constraints = _constraints(p) if with_constraints else {}
    if constraints:
        entry["constraints"] = constraints
    return entry


def _enum(p):
    """The master JSON enum of p's choices, ascending as a JS object orders its whole-number keys (the
    form's generator): 0, 1, ... then -1, -2, ..."""
    items = sorted(((int(str(k).strip()), v.strip()) for k, v in p.choices.items()),
                   key=lambda kv: (kv[0] < 0, kv[0]))
    return {str(k): v for k, v in items}


def _constraints(p):
    """The master JSON range: the given min / max, within uint32's range for an unsigned type."""
    if p.gui_widget in ("dropdown", "toggle", "radio"):
        return {}                           # the enum lists the allowed values
    lo_hi = None if p.array else UNSIGNED_DTYPES.get(PARAM_TYPES.get(p.type))
    out = {"min": lo_hi[0], "max": lo_hi[1]} if lo_hi else {}
    as_type = float if p.type in ("float", "double") or is_template_type(p.type) else (lambda v: v)    # a float's range is written as floats
    if p.min is not None:
        out["min"] = as_type(p.min)
    if p.max is not None:
        out["max"] = as_type(p.max)
    return out


def _ctor_field(p, runtime):
    """The parameter struct p sets its field in: TunableParams for a runtime parameter, else Config.
    The field is p's name (the generated node names each field after its parameter, as tisp reads it)."""
    return {"struct": "tunable" if runtime else "build"}


def _param_gui(p, runtime_only=False):
    """The parameter's gui block. With no widget chosen: a table for an array, a
    dropdown for a bool (it has an enum), a text_input otherwise."""
    widget = p.gui_widget or ("table" if p.array else "dropdown" if p.type == "bool" else "text_input")
    gui = {"widget": GUI_WIDGETS.get(widget, widget)}
    if p.step is not None:
        gui["step"] = float(p.step) if p.type == "float" else p.step
    if widget == "xy_pad":                  # the pad's two parameters share its xy_pad name
        gui["xy_pad"] = p.xy_pad
        gui["xy_axis"] = p.xy_axis
        if p.xy_labels:
            gui["xy_labels"] = list(p.xy_labels)
        if p.xy_corners:
            gui["xy_corners"] = True
    if widget == "polar_pad" and p.polar_targets:
        gui["polar_targets"] = dict(p.polar_targets)
    if p.precision is not None:
        gui["precision"] = p.precision
    if widget == "file_picker":             # as fir's coeffs
        gui["file_type"] = p.file_type or "csv"
        gui["placeholder"] = p.placeholder or f"Upload {p.name} as a .csv file"
    else:
        if p.file_type:
            gui["file_type"] = p.file_type
        if p.placeholder:
            gui["placeholder"] = p.placeholder
    for key, value in (("columns", p.gui_columns), ("stageConfigs", p.gui_stage_configs),
                       ("grouping", p.gui_grouping), ("validate", p.gui_validate)):
        if value:
            gui[key] = copy.deepcopy(value)
    gui["tooltip"] = param_description(p)
    if p.conditional_disable:
        gui["conditional_disable"] = copy.deepcopy(p.conditional_disable)
    if runtime_only:
        gui["runtime_only"] = True
    return gui


def _constructor_args(op):
    """(parameter_name, source) of each constructor argument the node takes, in order."""
    unused = set()
    if not op.states:
        unused.add("states")
    if op.scratch is None:
        unused |= {"scratch", "scratch_bytes"}
    if not (node_build_params(op) or op.codegen_values):
        unused.add("build_params")
    if not (op.runtime_params or op.bypass):
        unused.add("tunable_params")
    return [(name, source) for name, source in CONSTRUCTOR_ARGS if name not in unused]


def _port_label(prefix, index, count):
    """The GUI port label, fixed: In / Out, or In 1, In 2, ... with several ports."""
    return prefix if count == 1 else f"{prefix} {index + 1}"


def build(op: CustomOperator) -> dict:
    """Return the draft master JSON for op; raise IntakeError when the fields have errors."""
    errors = check(op)
    if errors:
        raise IntakeError(errors)

    layouts = [l for l in LAYOUTS if l in op.supported_layouts]
    default_layout = op.default_layout or layouts[0]

    var_in, var_out = variadic_sides(op)
    in_channels, in_samples = op.inputs[0].axis_names() if op.inputs else DEFAULT_AXES
    in_count = variadic_count_name(op, "inputs")
    out_count = variadic_count_name(op, "outputs")

    in_count_param = None
    out_count_param = None
    if var_in:
        for p in op.build_time_params:
            if getattr(p, "is_variadic_count", None) == "inputs" or p.name == in_count:
                in_count_param = p
                break
    if var_out:
        for p in op.build_time_params:
            if getattr(p, "is_variadic_count", None) == "outputs" or p.name == out_count:
                out_count_param = p
                break

    def in_spec(port):
        axes = list(port.shape_axes())
        if not port.variadic:
            if port.dims:
                return {"dims": [axes[1], axes[0]]}
            return shape_spec(layouts, *axes)
        if port.stream_axis in STREAM_AXES:      # the axis that differs per stream: name[i]
            k = STREAM_AXES.index(port.stream_axis)
            axes[k] = f"{axes[k]}[i]"
        return variadic_spec(layouts, "inputs", in_count, *axes)

    signal_inputs = [{
        "index": i,
        "name": port.name,
        **({"description": port.description.strip()} if port.description.strip() else {}),
        "supported_dtypes": list(port.dtypes),
        "shape_spec": in_spec(port),
        "gui": {"label": _port_label("In", i, len(op.inputs))},
    } for i, port in enumerate(op.inputs)]

    def axis(port, value, same):
        if value == "sum":                   # every input stream's extent on this axis, together
            return f"sum({same})"
        return same if same_as_input_index(port) is not None or value == "same" else str(value)

    def out_spec(port):
        ref_idx = same_as_input_index(port)
        if ref_idx is not None and ref_idx < len(op.inputs):
            ref_ch, ref_smp = op.inputs[ref_idx].axis_names()
        else:
            ref_ch, ref_smp = in_channels, in_samples
        if port.variadic:
            axes = [ref_ch, ref_smp]
            axes[STREAM_AXES.index(port.split_axis)] = f"{VARIADIC_LISTS[port.split_axis]}[i]"
            return variadic_spec(layouts, "outputs", out_count, *axes)
        ch, smp = axis(port, port.channels, ref_ch), axis(port, port.block_size, ref_smp)
        if port.dims or (ref_idx is not None and ref_idx < len(op.inputs) and op.inputs[ref_idx].dims):
            return {"dims": [smp, ch]}
        return shape_spec(layouts, ch, smp)

    signal_outputs = [{
        "index": i,
        "name": port.name,
        **({"description": port.description.strip()} if port.description.strip() else {}),
        "shape_spec": out_spec(port),
        "dtype": out_dtype_of(op, port) if out_dtype_plan(op)["kinds"][i][0] != "same"
        else {"mode": "relation", "specifier": "same"},       # a sharer's dtype is its templated output's (dtype_from)
        **({"dtype_from": out_dtype_plan(op)["kinds"][i][1]} if out_dtype_plan(op)["kinds"][i][0] == "same" else {}),
        "gui": {"label": _port_label("Out", i, len(op.outputs))},
    } for i, port in enumerate(op.outputs)]

    # Relay arguments: signal inputs first, then arrays (coefficients), then scalar
    # config parameters (the order used by the existing descriptors).
    next_index = len(op.inputs)
    embedded, constants, config = [], [], []
    param_id = 1 if op.bypass else 0        # bypassMode is ID 0
    for p, tunable in ([(p, False) for p in op.build_time_params]
                       + [(p, True) for p in op.runtime_params]):
        if not p.array:
            continue
        entry = {"relay_input_index": next_index, "name": _display_name(p), "parameter_name": p.name,
                 "dtype": array_dtype(p, op), "shape_spec": array_shape(p),
                 **({"kernel_layout": p.kernel_layout} if p.kernel_layout else {}),
                 "default": _default(p)}
        if p.choices:                       # a checkbox, toggle or radio per element
            entry["enum"] = _enum(p)
        constraints = _constraints(p)
        if constraints:
            entry["constraints"] = constraints
        if tunable:
            entry["tunable"] = {"enabled": True, "param_id": param_id}
            param_id += 1
        entry["ctor_field"] = _ctor_field(p, tunable)
        entry["gui"] = _param_gui(p)
        embedded.append(entry)
        next_index += 1
    for p in op.build_time_params:
        if p.array:
            continue
        if p is in_count_param or p is out_count_param or p.shape_only:
            continue
        constants.append({"relay_input_index": next_index, **_scalar_entry(p, op),
                          "ctor_field": _ctor_field(p, False), "gui": _param_gui(p)})
        next_index += 1
    # A runtime scalar is a Relay argument too, set on the running graph (setParams) through its
    # TunableParams field, as balance_fader's balance is; only bypassMode stays a config param.
    for p in op.runtime_params:
        if p.array:
            continue
        constants.append({"relay_input_index": next_index, **_scalar_entry(p, op),
                          "tunable": {"enabled": True, "param_id": param_id},
                          "ctor_field": _ctor_field(p, True), "gui": _param_gui(p)})
        next_index += 1
        param_id += 1
    # A shape-only constant (panning's num_out_channels) sets no struct field: it follows the settings above.
    for p in op.build_time_params:
        if p.shape_only and not p.array:
            constants.append({"relay_input_index": next_index, **_scalar_entry(p, op), "gui": _param_gui(p)})
            next_index += 1
    # A variadic side's stream count: the node reads it from its buffer list (numBufs),
    # so it sets no struct field.
    split_axis = op.outputs[0].split_axis if var_out else None
    if var_in:
        constants.append(count_constant("inputs", next_index, in_count, in_count_param))
        next_index += 1
    if var_out:
        constants.append(count_constant("outputs", next_index, out_count, out_count_param, VARIADIC_LISTS.get(split_axis)))
        next_index += 1
    if var_out:
        config.append(stream_list_param(split_axis, (in_channels, in_samples)[STREAM_AXES.index(split_axis)], out_count,
                                   (out_count_param.list_description if out_count_param else "")))
    if (op.layout_param is not None and op.layout_param is not False) or layout_required(op):
        config.append(_layout_param(op.layout_param or None))
    if op.bypass:
        bypass = bypass_param(op.bypass_description)
        gui = _param_gui(bypass, runtime_only=True)
        # The GUI greys out the other runtime parameters while bypassed.
        other_params = [p.name for p in op.runtime_params if p.name != "bypassMode"]
        if other_params:
            gui["conditional_disable"] = {"when_value": "1", "disable_params": other_params}
        config.append({**_scalar_entry(bypass, op, with_constraints=False), "tunable": {"enabled": True, "param_id": 0},
                       "ctor_field": _ctor_field(bypass, True), "gui": gui})
    for out_dtype in out_dtype_ports(op):      # a setting of the call (DictAttrs), not a struct field: the node's TOut
        tooltip = out_dtype.dtype_description.strip() or f"Data type of {out_dtype.name}."
        config.append({"name": (out_dtype.dtype_display_name or "").strip() or out_dtype.dtype_parameter,
                       "parameter_name": out_dtype.dtype_parameter,
                       "dtype": "string", "default": out_dtype_default(out_dtype),
                       "enum": out_dtype_labels(out_dtype),
                       "gui": {"widget": "dropdown", "tooltip": tooltip}})
    # A custom node with coefficients or state may keep them in L2 (default) or DDR.
    if op.library == CUSTOM_LIBRARY and (op.states or any(p.array for p in op.build_time_params + op.runtime_params)) \
            and not any(q.get("parameter_name") == "residence" for q in config):
        config.append({"name": "Memory Residence", "parameter_name": "residence", "dtype": "string", "default": "l2",
                       "enum": {"l2": "L2", "ddr": "DDR"},
                       "gui": {"widget": "dropdown",
                               "tooltip": "Where the node's state and coefficients live: L2 (default) or DDR. DDR frees L2 "
                                          "but the kernel reads them in place, which is slower."}})

    # A variadic side has no static buffer policy: each stream's size and pitch come from its own shape ('per_stream').
    # Otherwise each port has its own policy: memory.input / memory.output is that one policy for a single port, and
    # a list, one per port in order, for several; entry k reads its own port's shape as dim0/dim1 (out_dim0/out_dim1).
    dims = axes_to_dims(op)   # buffer formulas reach the master JSON over dim0/dim1

    def in_policy(k, port):
        ch, smp = port.channels, port.block_size
        size = port.size_formula if port.size_formula and not is_standard_size(port.size_formula, ch, smp) else "dim0 * dim1 * dtype_size"
        pitch = port.pitch_formula if port.pitch_formula and not is_standard_pitch(port.pitch_formula, smp, ch) else "dim1 * dtype_size"
        if fixed_port_dtype(op, port):
            # dtype_size is the template input's element size: a fixed-type input's buffer is in its own element size
            elem = str(DTYPE_TABLES.get_dtype_size(fixed_port_dtype(op, port)))
            size, pitch = (re.sub(r"\bdtype_size\b", elem, f) for f in (size, pitch))
        elif input_root(op, k) not in (None, dtype_plan(op)["primary"]):
            # another template input's (or its sharer's) buffer is in the element size of what it receives
            size, pitch = (re.sub(r"\bdtype_size\b", f"in{k}_dtype_size", f) for f in (size, pitch))
        to_dims = axes_to_dims(op, in_index=k)
        return {"size_formula": to_dims(size), "pitch_key": port.pitch_key or ("in_pitch_bytes" if k == 0 else f"in{k}_pitch_bytes"),
                "pitch_formula": to_dims(pitch)}

    out_plan = out_dtype_plan(op)

    def out_policy(k, port):
        ref_idx = same_as_input_index(port)
        if ref_idx is not None and ref_idx < len(op.inputs):
            ref_ch, ref_smp = op.inputs[ref_idx].axis_names()
            is_same = True
            in_idx = ref_idx
        else:
            ref_ch, ref_smp = op.inputs[0].axis_names() if op.inputs else DEFAULT_AXES
            is_same = False
            in_idx = 0
        ch = ref_ch if is_same or port.channels == "same" else port.channels
        smp = ref_smp if is_same or port.block_size == "same" else port.block_size
        size = "out_dtype_size" if port.dtype_relation != "same" else "dtype_size"
        typed_by_input = port.dtype_relation == "same" and out_plan["kinds"][k][0] == "input" \
            and valid_dtype_input(op, port)
        if typed_by_input:
            size = f"in{port.dtype_input}_dtype_size"      # the element size of the input whose type the output has
        elif out_plan["typed_by_kind"]:
            # each output's buffer is in the element size of its own type: output 0's out_dtype_size, a later
            # output's out<k>_dtype_size, the input's dtype_size, or a fixed type's literal size
            size = ("dtype_size" if out_plan["kinds"][k][0] == "input"
                    else "out_dtype_size" if k == 0 and not out_plan["explicit"]      # the first output's, fixed too
                    else str(DTYPE_TABLES.get_dtype_size(out_fixed_dtype(op, k))) if out_fixed_dtype(op, k)
                    else "out_dtype_size" if k == 0 else f"out{k}_dtype_size")
        dflt_size = f"dim0 * dim1 * {size}" if is_same else f"out_dim0 * out_dim1 * {size}"
        dflt_pitch = f"dim1 * {size}" if is_same else f"out_dim1 * {size}"
        out_size = (port.size_formula if port.size_formula and not is_standard_size(port.size_formula, ch, smp, (ref_ch, ref_smp))
                    else dflt_size)
        out_pitch = port.pitch_formula if port.pitch_formula and not is_standard_pitch(port.pitch_formula, smp, ch) else dflt_pitch
        to_dims = axes_to_dims(op, in_index=in_idx, out_index=k)
        return {"size_formula": to_dims(out_size), "pitch_key": port.pitch_key or ("out_pitch_bytes" if k == 0 else f"out{k}_pitch_bytes"),
                "pitch_formula": to_dims(out_pitch)}

    in_mem = "per_stream" if var_in else None
    if not var_in and op.inputs:
        in_mem = [in_policy(k, port) for k, port in enumerate(op.inputs)]
        in_mem = in_mem[0] if len(in_mem) == 1 else in_mem
    out_mem = "per_stream" if var_out else None
    if not var_out and op.outputs and not op.inplace:    # an in-place node's output is its input buffer: no policy
        out_mem = [out_policy(k, port) for k, port in enumerate(op.outputs)]
        out_mem = out_mem[0] if len(out_mem) == 1 else out_mem

    memory = {
        "default_layout": default_layout,
        **({"uses_fft": True} if op.library == "fftlib" or op.uses_fft else {}),   # omitted when false
        **({"inplace": True} if op.inplace else {}),
        **({} if has_handle(op) else {"uses_handle": False}),   # omitted when true, as for every SDK library node
        "input": in_mem,
        **({} if op.inplace else {"output": out_mem}),
        "scratch": None if op.scratch is None else {
            "description": op.scratch_description.strip() or "scratch", "ptr_key": "scratch_ptr",
            "size_formula": str(dims(op.scratch))},
        "persistent": {
            f"{op.name}_{{instance}}_{s.name}": _persistent_entry(s, dims) for s in op.states
        } or None,
    }

    display = op.display_name.strip() if op.display_name else _title_case(op.name.replace("_", " "))
    socs = [d for d in DEVICES if d in (op.supported_socs or op.supported_devices)]
    typed_out = out_typed_port(op)
    # A source (no inputs) takes its template type from its outputs only
    tmpl_inputs = template_inputs(op) if op.inputs else []
    template_from = " + ".join(
        ([f"signal_inputs[{k}].dtype" for k in tmpl_inputs] if not (template_output_only(op) and typed_out is not None) else [])
        + ([f"signal_outputs[{op.outputs.index(typed_out)}].dtype"] if typed_out is not None else [])
        + [f"signal_outputs[{k}].dtype" for k, _ in out_extra_templates(op)])
    if not template_from and op.outputs and not op.inputs:
        template_from = "signal_outputs[0].dtype"       # a source whose outputs are all fixed: T is output 1's type
    if len(tmpl_inputs) > 1:
        for k, (kind, j) in enumerate(dtype_plan(op)["kinds"]):
            if kind == "same":
                signal_inputs[k]["dtype_from"] = j
    desc = {
        "$schema": "../schemas/operator_v1.schema.json",
        "schema_version": "1.0",
        **({"supported_socs": socs} if socs else {}),
        "name": op.name,
        "master_id": op.id,
        "display_name": display,
        "doc_path": op.doc_path.strip(),
        "library": op.library,
        "supported_layouts": layouts,
        "supported_devices": socs,
        "signal_inputs": signal_inputs,
        "signal_outputs": signal_outputs,
        **({"shape_helpers": axes} if (axes := {k: v for k, v in (("computed", op_derived(op)), ("allowed", op_allowed(op))) if v}) else {}),
        "parameters": {
            "construction_constants": constants,
            "config_params": config,
            "embedded_params": embedded,
            # The constructor template's arguments are resolved by their constructor_arg_order name;
            # codegen_params are only the values codegen computes (fir's coeffPitchBytes).
            "codegen_params": [_codegen_value_param(cv, dims) for cv in op.codegen_values],
        },
        "memory": memory,
        "tvm": {"op_name": f"tisp_{op.name}", "pattern": "OPAQUE",
                **({"pyeval": _pyeval_entry(op.pyeval)} if op.pyeval
                   else {"pyeval": dict(INPLACE_PYEVAL)} if op.inplace else {})},
        "codegen": {"tisp_class_full": tisp_class_full(op), "template_from": template_from,
                    **({"config_templated": True} if config_templated(op) else {}),
                    "constructor_arg_order": [name for name, _ in _constructor_args(op)]},
        "gui": {"group": op.gui.group, "shapeWidget": node_shape(op),
                "iconWidget": op.gui.icon_widget.strip(),
                **({"iconFile": op.gui.icon_file.strip()} if getattr(op.gui, "icon_file", "").strip() else {}),
                "tooltip": op.description.strip() or op.name},
    }
    if library_rule(op.library, "testing_fields"):
        desc["test"] = {**({"sdk_cases": _sdk_cases_entry(op.sdk_cases)} if op.sdk_cases else {}),
                        "tolerance": tolerance_block(op.tolerance),
                        "signal_chain": signal_chain_block(op.signal_chain, bool(op.states))}
    return desc


SIGNAL_CHAIN_DEFAULTS = {"category": "standard", "ranges": {}, "stateful": False}   # stateful: False unless the operator has state buffers


def tolerance_block(block):
    """test.tolerance with every key of TOLERANCE_DEFAULTS: the given block's values, the defaults for the
    keys it leaves out (an imported operator keeps its own; a new one gets the defaults)."""
    block = copy.deepcopy(block or {})
    return {**{k: block.pop(k, v) for k, v in TOLERANCE_DEFAULTS.items()}, **block}


def signal_chain_block(block, stateful=False):
    """test.signal_chain with every key of SIGNAL_CHAIN_DEFAULTS (category, ranges, stateful): the given block's
    values, the defaults for the keys it leaves out (an imported operator keeps its own; a new one gets the defaults;
    `stateful` defaults to `stateful`, true when the operator has state buffers), in SIGNAL_CHAIN_ORDER. Fields that
    belong to one category are written only for it; dru_offloaded only when true."""
    block = copy.deepcopy(block or {})
    kind = block.get("category") or "standard"
    declared = block.pop("stateful", None)
    res = {k: block.pop(k, v) for k, v in copy.deepcopy(SIGNAL_CHAIN_DEFAULTS).items()}
    res["category"] = kind
    res["stateful"] = bool(stateful) if declared in (None, "") else declared
    for k, v in block.items():
        if v is None or v == "":
            continue
        if k in ("internal", "conversions", "input_range", "dru_offloaded") and not v:
            continue
        if k == "spectrum_role" and kind != "spectrum":
            continue
        if k == "conversions" and kind != "dtype_converter":
            continue
        if k == "max_channels":
            res[k] = int(v)
            continue
        res[k] = v
    return {**{k: res[k] for k in SIGNAL_CHAIN_ORDER if k in res}, **{k: v for k, v in res.items() if k not in SIGNAL_CHAIN_ORDER}}


# An in-place node never changes the signal: its reference is the identity (descriptor tvm.pyeval.run)
INPLACE_PYEVAL = {"run": "y = x"}


def _pyeval_entry(pe):
    """tvm.pyeval from the Operator Spec's pyeval: the model, and args as name -> expression, blanks dropped."""
    out = {"model": str(pe.get("model") or "").strip()}
    args = pe.get("args")
    if isinstance(args, dict):
        args = {str(n).strip(): e.strip() for n, e in args.items() if str(n).strip() and isinstance(e, str) and e.strip()}
    if args:
        out["args"] = args
    return out


def _import_entry(v):
    """An import field (tvm.pyeval's and test.sdk_cases's): blanks dropped, one module as a string."""
    if isinstance(v, list):
        v = [x.strip() for x in v if isinstance(x, str) and x.strip()]
        return v[0] if len(v) == 1 else v
    return v.strip() if isinstance(v, str) else v


def _sdk_cases_entry(sc):
    """test.sdk_cases from the Operator Spec's sdk_cases: its fields in order, blanks dropped."""
    out = {}
    for k in SDK_CASES_FIELDS:
        v = sc.get(k)
        if k == "import":
            v = _import_entry(v)
        elif isinstance(v, str):
            v = v.strip()
        if v in (None, "", {}, []):
            continue
        out[k] = v
    return out


def _codegen_value_param(cv, dims):
    """codegen_params entry of a codegen value: its value (a formula over dim0/dim1, dims) sets the
    node's Config field."""
    entry = {"name": (cv.display_name or "").strip() or cv.name.replace("_", " ").title(), "parameter_name": cv.name,
             "description": cv.description.strip() or cv.name,
             "value": float(cv.value) if cv.type == "float" and is_number(cv.value)
             else str(dims(cv.value)) if isinstance(cv.value, str) else cv.value}
    if cv.type == "bool":
        entry["type"] = "bool"
    entry["ctor_field"] = {"struct": "build"}
    return entry


def _persistent_entry(state, dims):
    """memory.persistent entry of a state: its size over dim0/dim1 (dims), which tisp reads its
    rows and row length from (tisp.common.state_shape)."""
    size, alignment = state_formulas(state)
    entry = {"description": state.description.strip() or state.name, "size_formula": str(dims(str(size), exact=True))}
    if str(alignment if alignment is not None else "").strip() not in ("", "soc_alignment"):
        # soc_alignment: no alignment_formula, the planner aligns to the SoC's
        entry["alignment_formula"] = str(dims(str(alignment)))
    if state.residence not in (None, "l2"):
        entry["residence"] = state.residence
    if not state.clear_on_reset:
        # Not history: the signal chain generator counts only buffers reset clears as state
        entry["clear_on_reset"] = False
    return entry


# master JSON dtype -> C++ type (size_t imports as uint32_t, T as float32/INPUT_DTYPE, TOut as OUTPUT_DTYPE)
INTAKE_TYPES = {**{dt: cpp for cpp, dt in PARAM_TYPES.items() if cpp not in ("T", "TOut", STRING_TYPE)},
                INPUT_DTYPE: "T", OUTPUT_DTYPE: "TOut",
                **{f"signal_inputs[{k}].dtype": "T" for k in range(1, 8)}}


def _intake_port_type(desc, dtype):
    """The C++ type of an embedded param declared as a port's dtype ("signal_inputs[1].dtype"): that port's
    template parameter (T, T1, TOut, TOut1) or fixed type, from the descriptor's template_from / dtype_from; else
    the generic INTAKE_TYPES entry."""
    try:
        name = embedded_port_cpp_name(desc, dtype)
    except ValueError:
        name = None
    if name is not None and (is_template_type(name) or template_input_indices(desc)):
        return name
    return INTAKE_TYPES.get(dtype)


def _identity_port_type(desc, spec):
    """The C++ type (T, T<k>, TOut, TOut<k>) of a scalar whose dtype map is the identity on one port's dtypes:
    specifier input_dtype / output_dtype (index k, default the template input / output 0), every supported dtype of
    that port mapped to itself (float64 to float64) and no other key. Else None: the map
    stays a custom map."""
    if not isinstance(spec, dict) or spec.get("mode") != "map" or spec.get("specifier") not in ("input_dtype", "output_dtype"):
        return None
    dmap = spec.get("dtype_map")
    if not isinstance(dmap, dict) or not dmap:
        return None
    index = spec.get("index")
    if index is not None and (not isinstance(index, int) or isinstance(index, bool)):
        return None
    if spec["specifier"] == "input_dtype":
        k = template_input_index(desc) if index is None else index
        ports = desc.get("signal_inputs") or []
        port = next((q for q in ports if q.get("index") == k), None)
        dtypes = list((port or {}).get("supported_dtypes") or [])
        ref = f"signal_inputs[{k}].dtype"
    else:
        k = index or 0
        ins = desc.get("signal_inputs") or []
        tin = next((q for q in ins if q.get("index") == template_input_index(desc)), None)
        dtypes = []
        out_spec = next((q.get("dtype") for q in desc.get("signal_outputs") or [] if q.get("index", 0) == k), None)
        if isinstance(out_spec, dict) and out_spec.get("mode") == "parameter":
            # a dropdown parameter sets the output's dtype: its choices are the candidates
            params = desc.get("parameters") or {}
            enum = next((q.get("enum") for sec in ("config_params", "construction_constants") for q in params.get(sec) or []
                         if q.get("parameter_name") == out_spec.get("specifier")), None)
            dtypes = list(enum) if isinstance(enum, dict) else []
        for d in [] if dtypes else (tin or {}).get("supported_dtypes") or [None]:
            try:
                got = output_port_dtypes(desc, d)[k]
            except (ValueError, IndexError, KeyError, TypeError):
                return None
            if got and got not in dtypes:
                dtypes.append(got)
        ref = f"signal_outputs[{k}].dtype"
    if not dtypes or dmap != identity_dtype_map(dtypes):
        return None
    try:
        name = embedded_port_cpp_name(desc, ref)
    except ValueError:
        return None
    return name if is_template_type(name) else None


INTAKE_WIDGETS = {"slider": "slider", "dropdown": "dropdown", "text_input": "textbox", "checkbox": "checkbox",
                  "table": "table", "file_picker": "file_picker",
                  **{w: w for w in ("vertical_slider", "knob", "xy_pad", "polar_pad", "toggle", "radio", "counter",
                                    "level_meter")}}
_MISSING = object()     # a field the master JSON does not have: left out of the Operator Spec


def _given(v):
    """Whether v is set (not None, False, 0 or empty text); an empty list or dict counts as set."""
    return v is not None and v is not False and v is not _MISSING and v != "" and not (is_number(v) and v == 0)


def _title_case(text):
    return re.sub(r"[A-Za-z]+", lambda m: m.group(0)[0].upper() + m.group(0)[1:].lower(), text)


def _import_formula(text, channels, samples, layouts, out_names=(None, None), exact=False):
    """A master JSON formula in the form's terms: dim0/dim1 become input0's axis names, per layout (_axes_to_dims
    the other way round), so "(dim1 if is_interleaved else dim0)" is the channel axis. out_dim0/out_dim1 become
    output0's axis names the same way (out_names: [channels, samples], None where the axis is computed). layouts is
    None for an input whose shape_spec is plain dims (mat_trans): dim0/dim1 name the same axes in every layout.
    2**((x - 1).bit_length()) is pow2_ceil(x)."""
    f = str(text)

    def close(src, open_at):
        depth = 0
        for k in range(open_at, len(src)):
            if src[k] == "(":
                depth += 1
            elif src[k] == ")":
                depth -= 1
                if depth == 0:
                    return k
        return -1

    start = 0
    while True:
        at = f.find("2**(", start)
        if at < 0:
            break
        end = close(f, at + 3)
        inner = f[at + 4:end]
        m = None
        if end > 0 and inner.startswith("(") and inner.endswith(".bit_length()") \
                and close(inner, 0) == len(inner) - len(".bit_length()") - 1:
            m = re.match(r"^(.*\S)\s*-\s*1$", inner[1:close(inner, 0)], re.S)
        if not m:
            start = at + 4
            continue
        f = f[:at] + f"pow2_ceil({m.group(1).strip()})" + f[end + 1:]
        start = at
    if layouts is None:
        return f
    by_layout = {"interleaved": {"dim0": samples, "dim1": channels}, "planar": {"dim0": channels, "dim1": samples}}
    out_channels, out_samples = out_names
    for name, il, pl in ((out_samples, "out_dim0", "out_dim1"), (out_channels, "out_dim1", "out_dim0")):
        if name:
            by_layout["interleaved"][il] = name
            by_layout["planar"][pl] = name
    return per_layout(f, layouts, by_layout, exact)


def _circular_from_master(size_formula, alignment_formula):
    """The plain size and circular condition of a master JSON state written by state_formulas, or None when its
    formulas are not a circular state's."""
    size, align = parse_formula(size_formula), parse_formula(alignment_formula)
    if not size or not align:
        return None

    def is_block(t):
        return (t["t"] == "call" and t["func"].get("id") == "max" and len(t["args"]) == 2
                and t["args"][0] == {"t": "name", "id": "soc_circular_alignment"}
                and t["args"][1]["t"] == "call" and t["args"][1]["func"].get("id") == "pow2_ceil")

    def mult(left, right):
        return {"t": "bin", "op": "Mult", "left": left, "right": right}

    st = {}
    if align["t"] == "ifexp" and size["t"] == "ifexp" and unparse_formula(align["test"]) == unparse_formula(size["test"]) \
            and "soc_circular_alignment" in formula_names(align["body"], set()):
        st["size"], st["circular"] = unparse_formula(size["orelse"]), unparse_formula(align["test"])
        plain = unparse_formula(align["orelse"])
        if plain != "soc_alignment":
            st["alignment"] = plain
        circ, block = (unparse_formula(t) for t in circular_trees(size["orelse"]))
        if unparse_formula(size["body"]) != circ:
            st["circular_size"] = unparse_formula(size["body"])
        if unparse_formula(align["body"]) != block:
            st["circular_alignment"] = unparse_formula(align["body"])
    elif is_block(align):
        row, block = align["args"][1]["args"][0], unparse_formula(align)
        if unparse_formula(size) == block:
            plain = row
        elif size["t"] == "bin" and size["op"] == "Mult" and unparse_formula(size["right"]) == block:
            # rows * max(...): the row's factors follow the rows (rows * row_length * dtype_size)
            plain = (mult(mult(size["left"], row["left"]), row["right"]) if row["t"] == "bin" and row["op"] == "Mult"
                     else mult(size["left"], row))
        else:
            return None
        st["size"], st["circular"] = unparse_formula(plain), True
    else:
        return None
    sz, al = state_formulas(State(name="state", **st))
    return st if sz == unparse_formula(size) and al == unparse_formula(align) else None


def _js_number(v):
    """v as a number the way a master JSON value converts (true is 1), None when it is not one."""
    if isinstance(v, bool):
        return int(v)
    if is_number(v):
        return v
    try:
        return float(str(v).strip()) if str(v).strip() else 0
    except ValueError:
        return None


def _drop_missing(v):
    if isinstance(v, dict):
        return {k: _drop_missing(x) for k, x in v.items() if x is not _MISSING}
    if isinstance(v, list):
        return [_drop_missing(x) for x in v]
    return v


def intake_from_master(desc):
    """The Operator Spec that gives desc back, as far as an Operator Spec can express it, and notes naming what
    could not be carried over: (intake, notes). It inverts build(): the stream counts and the channel list of a
    multi-stream port are not parameters, a tunable entry is a runtime parameter (numbered by param_id), anything
    else a config one, and an enum of exactly 0=false, 1=true is a bool. Every axis is imported as a name: a master
    JSON holds no fixed channel or sample count (the Operator Spec does). tvm.pyeval and test.sdk_cases come
    back as they are. An existing SDK operator imports as a starting point: give it a new name and ID."""
    notes = []
    note = notes.append
    P, mem, test = desc.get("parameters") or {}, desc.get("memory") or {}, desc.get("test") or {}
    supported = desc.get("supported_layouts") if desc.get("supported_layouts") is not None else list(LAYOUTS)

    def at(seq, k):
        return seq[k] if isinstance(seq, list) and -len(seq) <= k < len(seq) else None

    def layout_of(spec):
        if _given(spec.get("interleaved")):
            return "interleaved", [at(spec["interleaved"], 1), at(spec["interleaved"], 0)]
        if _given(spec.get("planar")):
            return "planar", [at(spec["planar"], 0), at(spec["planar"], 1)]
        dims = spec.get("dims") or []
        return "dims", [at(dims, 1), at(dims, 0)]

    def text(a):
        """a written into a note or name as the master JSON value reads (1, 0.5, true)."""
        if a is None or a is _MISSING:
            return "undefined"
        if isinstance(a, bool):
            return "true" if a else "false"
        if isinstance(a, float) and a.is_integer():
            return str(int(a))
        return str(a)

    def per_stream_axis(a):
        return re.search(r"\[i\]$", text(a)) is not None

    def bare(a):
        return re.sub(r"\[i\]$", "", text(a))

    def names_of(spec):
        names = [bare(n if n is not None else DEFAULT_AXES[k]) for k, n in enumerate(layout_of(spec)[1])]
        return [n if IDENTIFIER.match(n) or is_literal_axis(n) else DEFAULT_AXES[k] for k, n in enumerate(names)]

    def layouts_of(spec):
        if _given(spec.get("dims")):
            return None
        return [l for l in LAYOUTS if l in supported
                and (_given(spec.get(l)) or _given(spec.get("interleaved")) or _given(spec.get("planar")))]

    ins = desc.get("signal_inputs") or []
    all_in_layouts = [layouts_of((inp or {}).get("shape_spec") or {}) for inp in ins]
    all_in_names = [names_of((inp or {}).get("shape_spec") or {}) for inp in ins]
    in0_spec = ((ins[0] if ins else None) or {}).get("shape_spec") or {}
    # dim0/dim1 follow the layout unless input0's axes are plain dims; a computed axis has the default name
    in0_layouts = all_in_layouts[0] if all_in_layouts else None
    in0_names = all_in_names[0] if all_in_names else DEFAULT_AXES
    # out_dim0/out_dim1 likewise, for an axis only the one output has (router's num_out_channels; not computed, not
    # per stream). A shared axis stays out_dim: generating writes the input's axis names as dim0/dim1.
    outs = desc.get("signal_outputs") or []
    out0_spec = ((outs[0] if outs else None) or {}).get("shape_spec") or {}

    def own_out_names(spec):
        all_in_axes = set(all_in_names[0]) if all_in_names else set()
        return [a if isinstance(a, str) and IDENTIFIER.match(a) and a not in all_in_axes else None
                for a in layout_of(spec)[1]]

    out0_names = own_out_names(out0_spec) if outs and not _given(out0_spec.get("is_variadic")) \
        and not _given(out0_spec.get("dims")) else [None, None]

    def num(v, exact=False):
        """A number, or a formula in the form's terms."""
        if not isinstance(v, str):
            return v
        if re.fullmatch(r"\d+", v.strip()):
            return int(v)
        return _import_formula(v, in0_names[0], in0_names[1], in0_layouts, out0_names, exact)

    def formula_of(v, names, layouts, out_names):
        if not isinstance(v, str):
            return v
        if re.fullmatch(r"\d+", v.strip()):
            return int(v)
        return _import_formula(v, names[0], names[1], layouts, out_names, False)

    def policy_of(policy, k):
        """Port k's memory policy: memory.input / memory.output itself for one port, entry k of its list for
        several."""
        found = at(policy, k) if isinstance(policy, list) else (policy if k == 0 else None)
        return found if _given(found) else None

    # Ports
    counts, lists, count_side = set(), set(), {}
    inputs = []
    old_max_channels = None
    for i, port in enumerate(ins):
        spec = port.get("shape_spec") or {}
        kind, (ch, smp) = layout_of(spec)

        def axis(a, dflt, label):
            name = bare(a if a is not None else dflt)
            if is_literal_axis(name) and not _given(spec.get("is_variadic")):
                return name         # a fixed literal axis ("1": a mono input's channels) stays as written
            if not IDENTIFIER.match(name):
                # input 1's computed axis stays its formula (tisp solves its own name from the input's extent)
                if i == 0 and not _given(spec.get("is_variadic")):
                    return text(a)
                note(f"Input {i + 1}: the {label} axis '{text(a)}' is an expression; imported as {dflt}")
                return dflt
            return name

        # An input's data types: supported_dtypes, or in a descriptor written before it was standardized, dtype
        dtypes = port.get("supported_dtypes")
        if dtypes is None and isinstance(port.get("dtype"), (list, str)):
            dtypes = port["dtype"] if isinstance(port["dtype"], list) else [port["dtype"]]
            note(f"Input {i + 1}: data types read from 'dtype', the older name of 'supported_dtypes'")
        inp = {"name": port.get("name", _MISSING), "channels": axis(ch, DEFAULT_AXES[0], "channel"),
               "block_size": axis(smp, DEFAULT_AXES[1], "sample"),
               "dtypes": [d for d in (dtypes or []) if d in PORT_DTYPES]}
        if kind == "dims" and not _given(spec.get("is_variadic")):
            inp["dims"] = True
        if not inp["dtypes"]:
            note(f"Input {i + 1}: no data types in the master JSON; select them in the form")
        if port.get("max_channels") is not None and old_max_channels is None:
            try:
                old_max_channels = int(port["max_channels"])
            except (ValueError, TypeError):
                pass
        if _given(port.get("description")):
            inp["description"] = port["description"]
        if _given(spec.get("is_variadic")):
            counts.add(spec.get("total_elements"))
            count_side[spec.get("total_elements")] = "inputs"
            inp["variadic"] = True
            inp["count_param"] = spec.get("total_elements", _MISSING)
            inp["stream_axis"] = "channels" if per_stream_axis(ch) else "samples" if per_stream_axis(smp) else None
        pol = policy_of(mem.get("input"), i)
        if isinstance(pol, dict):
            # in<i>_dtype_size is the form's dtype_size of a template input
            pol = {k: re.sub(rf"\bin{i}_dtype_size\b", "dtype_size", v) if isinstance(v, str) else v
                   for k, v in pol.items()}
        if isinstance(pol, dict) and not _given(spec.get("is_variadic")):     # its own policy, over its own axes
            names = in0_names if i == 0 else names_of(spec)
            layouts = in0_layouts if i == 0 else layouts_of(spec)
            if _given(pol.get("size_formula")) and not is_standard_size(pol["size_formula"], names[0], names[1]):
                inp["size_formula"] = formula_of(pol["size_formula"], names, layouts, out0_names)
            if _given(pol.get("pitch_formula")) and not is_standard_pitch(pol["pitch_formula"], names[1], names[0]):
                inp["pitch_formula"] = formula_of(pol["pitch_formula"], names, layouts, out0_names)
        if isinstance(pol, dict) and _given(pol.get("pitch_key")) and \
                pol["pitch_key"] != ("in_pitch_bytes" if i == 0 else f"in{i}_pitch_bytes"):
            inp["pitch_key"] = pol["pitch_key"]      # a name of its own is kept
        inputs.append(inp)

    # An output whose data type is a parameter's (type_convert's output_dtype): the parameter is the output's own
    # dropdown of data types, not imported as a parameter
    dtype_params = set()

    def tooltip_of(p):
        """The parameter's tooltip (an older descriptor: its description), blank when it is just the name."""
        text_ = (p.get("gui") or {}).get("tooltip")
        if not _given(text_):
            text_ = p.get("description")
        return text_ if _given(text_) and text_ != p.get("parameter_name") else ""

    def out_dtype_from_master(out, dtype):
        mode = dtype.get("mode")
        if mode == "fixed":
            out.update({"dtype_relation": "fixed", "dtype_fixed": dtype.get("specifier")})
            return
        if mode == "map":
            out.update({"dtype_relation": "map", "dtype_map": dict(dtype.get("dtype_map") or {})})
            return
        name = dtype.get("specifier")
        p = next((q for q in (P.get("construction_constants") or []) + (P.get("config_params") or [])
                  if q.get("parameter_name") == name or q.get("name") == name), None)
        keys = list(p["enum"]) if p and _given(p.get("enum")) else None
        choices = [d for d in keys if d in PORT_DTYPES] if keys is not None else list(PORT_DTYPES)
        if keys is not None and len(choices) < len(keys):
            note(f"Output: the data types {', '.join(d for d in keys if d not in PORT_DTYPES)} of '{name}' are not "
                 "port data types; not imported")
        # Labels other than the data type itself (type_convert's float64=double) keep {data type: label}
        labelled = keys is not None and any(p["enum"][d] != d for d in choices)
        out.update({"dtype_relation": "parameter", "dtype_parameter": name,
                    "dtype_choices": {d: p["enum"][d] for d in choices} if labelled else choices})
        if p and p.get("default") in choices:
            out["dtype_default"] = p["default"]
        tip = p and tooltip_of(p)
        if tip and tip != f"Data type of {text(out.get('name'))}.":
            out["dtype_description"] = tip
        if p and _given(p.get("name")) and p["name"] != p.get("parameter_name"):
            out["dtype_display_name"] = p["name"]
        if p:
            dtype_params.add(p.get("parameter_name"))
        if _given(dtype.get("allowed_dtypes")):
            out["dtype_allowed"] = {k: list(v) for k, v in dtype["allowed_dtypes"].items()}
        unset = dtype.get("unspecified_dtype") or {}
        if unset:
            out["unspecified_dtype"] = unset
            note(f"Output: unset, '{name}' gives {', '.join(f'{a} -> {b}' for a, b in unset.items())}")

    tmpl_in_ks = [int(k) for k in re.findall(r"signal_inputs\[(\d+)\]\.dtype",
                                             str((desc.get("codegen") or {}).get("template_from") or ""))]
    outputs = []
    for i, port in enumerate(outs):
        spec = port.get("shape_spec") or {}
        out = {"name": port.get("name", _MISSING)}
        if _given(port.get("description")):
            out["description"] = port["description"]
        if (port.get("dtype") or {}).get("mode") in ("parameter", "fixed", "map"):
            out_dtype_from_master(out, port["dtype"])
        rel = port.get("dtype") or {}
        if rel.get("mode") == "relation" and isinstance(rel.get("index"), int) and not isinstance(rel.get("index"), bool) \
                and rel["index"] != (tmpl_in_ks[0] if tmpl_in_ks else 0):
            out["dtype_input"] = rel["index"]       # typed by input k, not the template input
        if _given(spec.get("is_variadic")):
            counts.add(spec.get("total_elements"))
            count_side[spec.get("total_elements")] = "outputs"
            _, (ch, smp) = layout_of(spec)
            split = "samples" if per_stream_axis(smp) and not per_stream_axis(ch) else "channels"
            for a in (ch, smp):
                if per_stream_axis(a):
                    lists.add(bare(a))
            out.update({"variadic": True, "split_axis": split, "count_param": spec.get("total_elements", _MISSING)})
            outputs.append(out)
            continue
        kind_out, (ch, smp) = layout_of(spec)
        matched_in_idx = None
        for in_idx, in_nms in enumerate(all_in_names):
            if text(ch) == in_nms[0] and text(smp) == in_nms[1]:
                matched_in_idx = in_idx
                break
        if matched_in_idx == 0:
            out["same_as_input"] = True
        elif matched_in_idx is not None:
            out["same_as_input"] = matched_in_idx + 1
        else:
            # An axis the output shares with an input keeps its name (num_channels), as the form's own default
            def value(a):
                return "sum" if re.fullmatch(r"sum\((\w+)\)", text(a)) else num(text(a))
            if kind_out == "dims":
                # Layout-free: kept as written (an is_interleaved test is not rewritten per layout)
                def value(a):
                    return int(text(a)) if re.fullmatch(r"[1-9]\d*", text(a)) else text(a)
                out["dims"] = True
            out.update({"same_as_input": False, "channels": value(ch), "block_size": value(smp)})
        pol = policy_of(mem.get("output"), i)
        if isinstance(pol, dict) and i:
            # out<i>_dtype_size is the form's out_dtype_size of a template output (size only: the pitch has no standard form with it)
            pol = {k: re.sub(rf"\bout{i}_dtype_size\b", "out_dtype_size", v) if k == "size_formula" and isinstance(v, str) else v
                   for k, v in pol.items()}
        if isinstance(pol, dict):      # its own policy: out_dim0/out_dim1 are its axes
            ref_idx = same_as_input_index(out)
            if ref_idx is not None and ref_idx < len(all_in_names):
                ref_names = all_in_names[ref_idx]
                ref_layouts = all_in_layouts[ref_idx]
                och, osmp = ref_names[0], ref_names[1]
            else:
                ref_names = in0_names
                ref_layouts = in0_layouts
                och = in0_names[0] if out["same_as_input"] else out["channels"]
                osmp = in0_names[1] if out["same_as_input"] else out["block_size"]
            out_names = out0_names if i == 0 else [None, None] if _given(spec.get("dims")) else own_out_names(spec)
            if _given(pol.get("size_formula")) and not is_standard_size(pol["size_formula"], och, osmp):
                out["size_formula"] = formula_of(pol["size_formula"], ref_names, ref_layouts, out_names)
            if _given(pol.get("pitch_formula")) and not is_standard_pitch(pol["pitch_formula"], osmp, och):
                out["pitch_formula"] = formula_of(pol["pitch_formula"], ref_names, ref_layouts, out_names)
            if _given(pol.get("pitch_key")) and pol["pitch_key"] != ("out_pitch_bytes" if i == 0 else f"out{i}_pitch_bytes"):
                out["pitch_key"] = pol["pitch_key"]      # a name of its own is kept
        outputs.append(out)

    # Parameters
    def skip(name):
        return name in counts or name in lists or name in dtype_params or name == LAYOUT_PARAM

    # is_interleaved: the canonical template (_layout_param), with the default and text the descriptor gives
    layout_entry = next((p for p in (P.get("construction_constants") or []) + (P.get("config_params") or [])
                         if p.get("parameter_name") == LAYOUT_PARAM), None)
    layout_param = None
    if layout_entry is not None:
        layout_param = {}
        if layout_entry.get("default", 1) != 1:
            layout_param["default"] = layout_entry["default"]
        tip = tooltip_of(layout_entry)
        if _given(tip) and tip != LAYOUT_TEXT:
            layout_param["tooltip"] = tip
        if layout_entry.get("enum") != LAYOUT_LABELS:   # kept as given: check() reports it, naming the operator
            layout_param["enum"] = copy.deepcopy(layout_entry.get("enum"))


    def widget_of(p, where):
        w = (p.get("gui") or {}).get("widget")
        if not _given(w):
            return None
        if w in INTAKE_WIDGETS:
            return INTAKE_WIDGETS[w]
        note(f"{where}: GUI widget '{w}' has no form equivalent; the default is used")
        return None

    def is_bool_enum(e):
        return isinstance(e, dict) and len(e) == 2 and e.get("0") == "false" and e.get("1") == "true"

    def is_default_zero(v):
        if isinstance(v, list):
            return len(v) == 1 and _js_number(v[0]) == 0
        return v is not _MISSING and _js_number(v) == 0

    in0_dtypes = ((desc.get("signal_inputs") or [{}])[0] or {}).get("supported_dtypes") or []
    both_floats = "float32" in in0_dtypes and "float64" in in0_dtypes


    def param(p, array):
        pname = p.get("parameter_name")
        where = f"Parameter '{pname}'"
        dtype_spec = p.get("dtype") if isinstance(p.get("dtype"), dict) else None
        identity_type = None if array else _identity_port_type(desc, dtype_spec)
        if identity_type:    # Same as Input k / Output k: the type is the port's template parameter, no map table
            p = {**p, "dtype": "float32"}
            dtype_spec = None
        elif dtype_spec and dtype_spec.get("specifier") in ("input_dtype", "output_dtype"):
            note(f"{where}: its data type is a map keyed by the {dtype_spec['specifier'].split('_')[0]}'s data type that is "
                 "not the identity (each data type to itself); only Same as Input k / Output k or a map keyed by another "
                 "parameter's value can be imported; not imported")
            return None
        elif dtype_spec:     # templated dtype: shown as one of its candidates, the mapping itself kept as read
            p = {**p, "dtype": param_generation_dtype(p)}
        # A float32 array is the node's element type T, as every SDK node declares it (fir pCoeffs), unless the
        # node takes float64 too: then T follows the input (signal_inputs[0].dtype) and float32 means float
        ptype = (identity_type if identity_type else "T" if array and p.get("dtype") == "float32" and not both_floats
                 else _intake_port_type(desc, p.get("dtype")) if port_dtype_ref(p.get("dtype"))
                 else STRING_TYPE if p.get("dtype") == "string" and not p.get("enum") and not array    # text
                 else INTAKE_TYPES.get(p.get("dtype")))
        if ptype == "bool" and array:
            ptype = None
        if not ptype:
            note(f"{where}: data type '{text(p.get('dtype'))}' cannot be a parameter here; not imported")
            return None
        q = {"name": pname, "type": ptype}
        if dtype_spec:
            q["dtype_map_spec"] = copy.deepcopy(dtype_spec)
        if _given(p.get("name")) and p["name"] != pname:
            q["display_name"] = p["name"]       # the GUI's name ("Filter Coefficients")
        if array:
            # Several axes stay axes ("num_coeff_channels, num_taps"), split at the top-level commas only
            axes = [a for a in split_axes(re.sub(r"^\s*\[|\]\s*$", "", str(p.get("shape_spec") or ""))) if a]
            q.update({"array": True, "size": num(axes[0]) if len(axes) == 1 else ", ".join(str(num(a)) for a in axes)})
        is_bool = not array and ptype == "bool"
        if is_bool:
            q["type"] = "bool"
        default = p.get("default", _MISSING)
        q["value"] = _given(default) if is_bool else copy.deepcopy(default) if isinstance(default, list) else default     # a 2-D default keeps its rows
        widget = widget_of(p, where)
        if widget and array and widget not in ARRAY_WIDGETS:
            note(f"{where}: an array takes a {', '.join(ARRAY_WIDGETS)} widget, not '{widget}'; the default is used")
            widget = None
        if widget and not (is_bool and widget == "dropdown" and is_bool_enum(p.get("enum"))):
            q["gui_widget"] = widget
        gui = p.get("gui") or {}
        if "step" in gui and widget in STEP_WIDGETS:
            q["step"] = gui["step"]
        elif "step" in gui:
            note(f"{where}: its step {text(gui['step'])} applies to a {', '.join(STEP_WIDGETS)} only; not imported")
        if _given(gui.get("precision")):
            q["precision"] = gui["precision"]
        if _given(gui.get("conditional_disable")) and not array and pname != BYPASS_PARAM:
            q["conditional_disable"] = copy.deepcopy(gui["conditional_disable"])
        if widget == "xy_pad":
            for key in ("xy_pad", "xy_axis", "xy_labels", "xy_corners"):
                if _given(gui.get(key)):
                    q[key] = gui[key]
        if widget == "polar_pad" and _given(gui.get("polar_targets")):
            q["polar_targets"] = dict(gui["polar_targets"])
        for gkey, qkey in (("columns", "gui_columns"), ("stageConfigs", "gui_stage_configs"),
                           ("grouping", "gui_grouping"), ("validate", "gui_validate")):
            if _given(gui.get(gkey)):
                q[qkey] = copy.deepcopy(gui[gkey])
        if array and _given(p.get("kernel_layout")):
            q["kernel_layout"] = p["kernel_layout"]
        tip = tooltip_of(p)
        if tip:
            q["tooltip"] = tip
        enum = p.get("enum")
        if _given(enum) and array and widget in CHOICE_WIDGETS:
            q["choices"] = dict(enum)       # a checkbox, toggle or radio per element
        elif _given(enum) and array:
            note(f"{where}: the allowed values {json.dumps(enum, separators=(',', ':'), ensure_ascii=False)} of an "
                 "array have no form field; not imported")
        if _given(enum) and not array and not (is_bool and is_bool_enum(enum)):
            q["choices"] = dict(enum)
        c = p.get("constraints") or {}
        if not _given(enum):
            if "min" in c and not (p.get("dtype") in UNSIGNED_DTYPES and c["min"] == UNSIGNED_DTYPES[p["dtype"]][0]):
                q["min"] = c["min"]
            if "max" in c and not (p.get("dtype") in UNSIGNED_DTYPES and c["max"] == UNSIGNED_DTYPES[p["dtype"]][1]):
                q["max"] = c["max"]
        if widget == "file_picker":       # its file type and placeholder, unless the generated defaults
            if _given(gui.get("file_type")) and gui["file_type"] != "csv":
                q["file_type"] = gui["file_type"]
            if _given(gui.get("placeholder")) and gui["placeholder"] != f"Upload {pname} as a .csv file":
                q["placeholder"] = gui["placeholder"]
        if array and widget == "file_picker":   # its values come from a .csv file: no min / max; a default is kept
            if "value" in q and is_default_zero(q["value"]):
                q.pop("value")                  # the generated 0 default
            dropped = [k for k in ("min", "max") if k in q]
            for k in ("min", "max"):
                q.pop(k, None)
            if dropped:
                note(f"{where}: a file picker takes its values from a .csv file; its "
                     f"{', '.join('default' if k == 'value' else k for k in dropped)} not imported")
        return q

    build, runtime = [], []
    for p in P.get("embedded_params") or []:
        if skip(p.get("parameter_name")):
            continue
        q = param(p, True)
        if q:
            (runtime if _given(p.get("tunable")) else build).append(
                ((p["tunable"].get("param_id") if _given(p.get("tunable")) else 0), q))
    list_texts = {p.get("parameter_name"): tooltip_of(p) for p in P.get("config_params") or []
                  if p.get("parameter_name") in lists}
    for p in P.get("construction_constants") or []:
        if p.get("parameter_name") in counts:       # a stream count: its own text and name carry over
            cname, side = p["parameter_name"], count_side[p["parameter_name"]]
            q = {"name": cname, "type": "int32_t", "is_variadic_count": side}
            if _given(p.get("name")) and p["name"] != f"{side[:-1].capitalize()} Ports":
                q["display_name"] = p["name"]
            if _given(tooltip_of(p)):
                q["tooltip"] = tooltip_of(p)
            if side == "outputs" and list_texts:
                q["list_description"] = next(iter(list_texts.values())) or ""
            build.append((0, q))
            continue
        if skip(p.get("parameter_name")):
            continue
        if _given(p.get("tunable")):
            note(f"Parameter '{p.get('parameter_name')}': a tunable construction constant is imported as a runtime "
                 "parameter")
        q = param(p, False)
        if q:
            if "ctor_field" not in p and not _given(p.get("tunable")):
                q["shape_only"] = True          # a constant that only shapes the streams: no Config field
            (runtime if _given(p.get("tunable")) else build).append(
                ((p["tunable"].get("param_id") if _given(p.get("tunable")) else 0), q))
    bypass = False
    for p in P.get("config_params") or []:
        if skip(p.get("parameter_name")):
            continue
        if p.get("parameter_name") == BYPASS_PARAM and _given(p.get("tunable")) and not _given(p.get("shape_spec")):
            bypass = True            # the Bypass tick box: bypassMode, always ID 0
            if p["tunable"].get("param_id") != 0:
                note(f"Bypass: bypassMode becomes runtime parameter ID 0 (it is {text(p['tunable'].get('param_id'))} "
                     "here); the other IDs follow it")
            continue
        if _given(p.get("shape_spec")):
            note(f"Parameter '{p.get('parameter_name')}': a list setting {p['shape_spec']} has no form equivalent; "
                 "not imported")
            continue
        if not _given(p.get("tunable")):
            note(f"Parameter '{p.get('parameter_name')}': a setting that is not tunable is imported as a runtime "
                 "parameter")
        q = param(p, False)
        if q:
            runtime.append(((p["tunable"].get("param_id") if _given(p.get("tunable")) else float("inf")), q))
    # build() lists arrays before scalars and numbers runtime arrays first: keep its order. The runtime
    # parameters follow the list bypassMode greys out (gui.conditional_disable.disable_params), which
    # build() writes in the form's order; else their IDs.
    runtime_params = [q for _, _, q in sorted(((pid, k, q) for k, (pid, q) in enumerate(runtime)),
                                              key=lambda e: (e[0], e[1]))]
    bypass_entry = next((p for p in P.get("config_params") or [] if p.get("parameter_name") == BYPASS_PARAM), {})
    bypass_cd = (bypass_entry.get("gui") or {}).get("conditional_disable") or {}
    order = bypass_cd.get("disable_params") or [] if isinstance(bypass_cd, dict) else []
    if isinstance(order, list):
        runtime_params.sort(key=lambda q: order.index(q["name"]) if q["name"] in order else len(order))
    build_params = [q for _, q in build if q.get("array")] + [q for _, q in build if not q.get("array")]
    bypass_description = tooltip_of(bypass_entry) if bypass else None

    # Memory
    prefix = f"{desc.get('name')}_{{instance}}_"
    states = []
    for key, pb in (mem.get("persistent") or {}).items():
        name = key[len(prefix):] if key.startswith(prefix) else re.sub(r"\W", "_", re.sub(r"\{instance\}_?", "", key, count=1))
        if not IDENTIFIER.match(name):
            name = f"state_{name}"
        # Exact: the size's factor order is the state's shape, so the layouts may not merge by value alone.
        # A circular state imports as its plain size and condition (state_formulas writes the rest).
        circ = _circular_from_master(pb.get("size_formula"), pb["alignment_formula"]) if "alignment_formula" in pb else None
        st = {"name": name, "size": num(circ["size"] if circ else pb.get("size_formula", _MISSING), True)}
        if circ:
            st["circular"] = True if circ["circular"] is True else num(circ["circular"])
            for k in ("alignment", "circular_size", "circular_alignment"):
                if k in circ:
                    st[k] = num(circ[k])
        elif "alignment_formula" in pb:
            st["alignment"] = num(pb["alignment_formula"])
        if _given(pb.get("description")) and pb["description"] != name:
            st["description"] = pb["description"]
        if pb.get("residence") not in (None, "l2"):
            st["residence"] = pb["residence"]
        if pb.get("clear_on_reset") is False:
            st["clear_on_reset"] = False
        states.append(st)
    scratch_pb = mem.get("scratch")
    scratch = num(scratch_pb.get("size_formula", _MISSING)) if _given(scratch_pb) else None
    scratch_description = (scratch_pb.get("description") or "") if _given(scratch_pb) \
        and scratch_pb.get("description") != "scratch" else ""

    # A value that sets a Config field (fir's enableMMA, coeffPitchBytes) is a codegen config parameter; one
    # passed as a constructor argument of its own has no form equivalent.
    codegen_values, positional = [], []
    for cp in (P.get("codegen_params") or []):
        if "source" in cp:
            continue
        if (cp.get("ctor_field") or {}).get("struct") != "build":
            positional.append(text(cp.get("parameter_name")))
            continue
        value = cp.get("value", _MISSING)
        if value in ("true", "false"):
            value = value == "true"      # an older descriptor's bool text
        vtype = "bool" if cp.get("type") == "bool" or isinstance(value, bool) else \
            "float" if isinstance(value, float) and not value.is_integer() else "size_t"
        entry = {"name": cp.get("parameter_name"), "type": vtype, "value": num(value) if isinstance(value, str) else value,
                 "codegen": True}
        if _given(cp.get("name")) and cp["name"] != _title_case(str(cp.get("parameter_name")).replace("_", " ")):
            entry["display_name"] = cp["name"]
        if _given(cp.get("description")) and cp["description"] != cp.get("parameter_name"):
            entry["tooltip"] = cp["description"]
        codegen_values.append(entry)
    if positional:
        note(f"codegen_params {', '.join(positional)} are constructor arguments of their own, not Config fields; "
             "the form generates a new node instead")
    if any(d.get("name") == desc.get("name") for d in existing_descriptors()):
        note(f"'{desc.get('name')}' is an existing operator: give the copy a new name and ID")
    devices = desc.get("supported_socs") or desc.get("supported_devices")
    note("Code and library files are not in the master JSON: check them in the form" if _given(devices)
         else "Supported devices, code and library files are not in the master JSON: check them in the form")

    uses_fft = bool(mem.get("uses_fft", False))
    if uses_fft and not library_rule(desc.get("library"), "features").get("uses_fft", True):
        uses_fft = False
        note(f"memory.uses_fft is always false for a {desc.get('library')} library operator: left out")
    gui = desc.get("gui") or {}
    intake = {
        "name": desc.get("name", _MISSING), "id": desc.get("master_id", _MISSING), "library": desc.get("library", _MISSING),
        "description": gui["tooltip"] if _given(gui.get("tooltip")) and gui["tooltip"] != desc.get("name") else "",
        "doc_path": desc.get("doc_path") or "",
        "uses_fft": uses_fft,
        "uses_handle": library_rule(desc.get("library"), "uses_own_library") or bool(mem.get("uses_handle", True)),
        "supported_layouts": list(desc.get("supported_layouts") or []), "default_layout": mem.get("default_layout") or None,
    }
    if _given(desc.get("display_name")):
        intake["display_name"] = desc["display_name"]
    if _given(devices):
        dev_list = [d for d in devices if d in DEVICES]
        intake["supported_devices"] = dev_list
        intake["supported_socs"] = dev_list
    node_gui = {"group": gui.get("group") or (LIBRARY_GUI_GROUPS.get(desc.get("library")) or "Utilities"),
                "icon_widget": gui.get("iconWidget") or ""}
    if gui.get("iconFile"):
        node_gui["icon_file"] = gui["iconFile"]
    if gui.get("shapeWidget") in NODE_SHAPES and gui["shapeWidget"] not in PORT_SHAPES:
        node_gui["shape_widget"] = gui["shapeWidget"]   # a port shape is picked again from the ports
    intake.update({"gui": node_gui,
                   "inputs": inputs, "outputs": outputs, "states": states, "scratch": scratch})
    if scratch_description:
        intake["scratch_description"] = scratch_description
    intake.update({"build_time_params": build_params + codegen_values, "bypass": bypass, "runtime_params": runtime_params})
    if _given(bypass_description) and bypass_description != bypass_param().tooltip:
        intake["bypass_description"] = bypass_description
    if layout_param is not None:
        intake["layout_param"] = layout_param
    elif {"interleaved", "planar"} <= set(desc.get("supported_layouts") or []) and library_rule(desc.get("library"), "testing_fields"):
        intake["layout_param"] = False      # layout-free (dims) shapes, no is_interleaved: none is added
    if (desc.get("codegen") or {}).get("template_from") == "signal_outputs[0].dtype":
        intake["template_output_only"] = True
    if (desc.get("codegen") or {}).get("config_templated"):
        intake["config_templated"] = True       # the SDK's <Class>Config is a class template
    tmpl_ks = [int(k) for k in re.findall(r"signal_inputs\[(\d+)\]\.dtype",
                                          str((desc.get("codegen") or {}).get("template_from") or ""))]
    if len(tmpl_ks) > 1:
        # several template inputs: each input's source is written out (template / same:<j> / fixed)
        for i, (port, inp) in enumerate(zip(ins, inputs)):
            frm = (port or {}).get("dtype_from")
            inp["dtype_source"] = "template" if i in tmpl_ks else \
                f"same:{frm}" if isinstance(frm, int) and not isinstance(frm, bool) else "fixed"
    elif tmpl_ks and tmpl_ks[0]:
        intake["template_input"] = tmpl_ks[0]
    out_ks = [int(k) for k in re.findall(r"signal_outputs\[(\d+)\]\.dtype",
                                         str((desc.get("codegen") or {}).get("template_from") or ""))]
    is_int = lambda v: isinstance(v, int) and not isinstance(v, bool)
    if len(out_ks) > 1 or any(is_int((p or {}).get("dtype_from")) for p in outs):
        # several template outputs, or one shared: each output's source is written out (template / same:<j> / fixed)
        for i, (port, out) in enumerate(zip(outs, outputs)):
            frm = (port or {}).get("dtype_from")
            if i in out_ks:
                out["dtype_source"] = "template"
            elif is_int(frm):
                out["dtype_source"] = f"same:{frm}"
            elif ((port or {}).get("dtype") or {}).get("mode") == "fixed":
                out["dtype_source"] = "fixed"
    if is_inplace(desc):
        intake["inplace"] = True
    pyeval = (desc.get("tvm") or {}).get("pyeval")
    if is_inplace(desc) and pyeval == INPLACE_PYEVAL:
        pyeval = None           # the identity is written again from inplace
    if isinstance(pyeval, dict) and pyeval:
        intake["pyeval"] = copy.deepcopy(pyeval)
    axes = desc.get("shape_helpers") if isinstance(desc.get("shape_helpers"), dict) else {}
    # An array's own axis (a formula over its element count) is computed again when the master JSON is built;
    # what else the descriptor computes or limits is carried as it is.
    own_sizes = {f"{(e or {}).get('parameter_name')}_size" for e in (desc.get("parameters") or {}).get("embedded_params") or []}
    carried = {
        "computed": {k: v for k, v in (axes.get("computed") or {}).items()
                    if not any(re.search(rf"\b{re.escape(n)}\b", str(v)) for n in own_sizes)},
        "allowed": {k: v for k, v in (axes.get("allowed") or {}).items()},
    }
    # An older descriptor gave its axes on the parameter (derived_axes / allowed_axes): they move into the shape_helpers block
    for e in (desc.get("parameters") or {}).get("embedded_params") or []:
        for old, new in (("derived_axes", "computed"), ("allowed_axes", "allowed")):
            moved = e.get(old) if isinstance(e, dict) else None
            if not isinstance(moved, dict) or not moved:
                continue
            for k, v in moved.items():
                if new == "computed" and any(re.search(rf"\b{re.escape(n)}\b", str(v)) for n in own_sizes):
                    note(f"Parameter {e.get('parameter_name')}: {old} '{k}' follows from the array's size; computed again")
                    continue
                if k in carried[new]:
                    note(f"Parameter {e.get('parameter_name')}: {old} '{k}' is already in the shape_helpers block; kept as there")
                    continue
                carried[new][k] = copy.deepcopy(v)
                note(f"Parameter {e.get('parameter_name')}: {old} '{k}' moved to the {new} axes of the shape_helpers block")
    carried = {k: copy.deepcopy(v) for k, v in carried.items() if v}
    if carried:
        intake["shape_helpers"] = carried
    if isinstance(test.get("sdk_cases"), dict) and test["sdk_cases"]:
        intake["sdk_cases"] = copy.deepcopy(test["sdk_cases"])
    if isinstance(test.get("tolerance"), dict) and test["tolerance"]:
        intake["tolerance"] = copy.deepcopy(test["tolerance"])
    if isinstance(test.get("signal_chain"), dict) and test["signal_chain"]:
        intake["signal_chain"] = copy.deepcopy(test["signal_chain"])
    if old_max_channels is not None:
        intake.setdefault("signal_chain", {"ranges": {}})
        if "max_channels" not in intake["signal_chain"]:
            intake["signal_chain"]["max_channels"] = old_max_channels
    return _drop_missing(intake), notes


def _specs_layout_dependent(specs) -> bool:
    """Layout-dependent: a per-layout shape, or a dims expression that reads is_interleaved."""
    return any(isinstance(sp, dict) and ({"interleaved", "planar"} & set(sp) or LAYOUT_PARAM in json.dumps(sp))
               for sp in specs)


def import_problems(desc) -> List[str]:
    """What makes an SDK master JSON invalid for the tool, each naming the descriptor (the import still
    returns its Operator Spec): the node's layout parameter (is_interleaved) is declared exactly when the
    operator supports both layouts, and its labels are the template's (0 = Planar, 1 = Interleaved)."""
    name = desc.get("name")
    try:
        DTYPE_TABLES.validate_output_dtype_index(desc)      # an output's dtype index names an existing input
    except ValueError as e:
        return [str(e)]
    if not library_rule(desc.get("library"), "testing_fields"):
        return []
    entries = [p for sec in ("construction_constants", "config_params")
               for p in (desc.get("parameters") or {}).get(sec) or [] if p.get("parameter_name") == LAYOUT_PARAM]
    both = {"interleaved", "planar"} <= set(desc.get("supported_layouts") or [])
    depends = _specs_layout_dependent([(p or {}).get("shape_spec") for side in ("signal_inputs", "signal_outputs")
                                       for p in desc.get(side) or []])
    out = []
    if both and depends and not entries:
        out.append(f"{name}: supports both layouts, so it takes the {LAYOUT_PARAM} parameter (the node's layout)")
    if entries and not both:
        out.append(f"{name}: supports one layout, so it takes no {LAYOUT_PARAM} parameter")
    for p in entries:
        if p.get("enum") != LAYOUT_LABELS:
            out.append(f"{name}: {LAYOUT_PARAM} enum {json.dumps(p.get('enum'), separators=(',', ':'))} must be exactly "
                       f"{json.dumps(LAYOUT_LABELS, separators=(',', ':'))}: 0 = Planar, 1 = Interleaved")
    return out


def pending_schema_items(desc: dict) -> List[str]:
    """Schema problems left in the draft (the later items), or [] without jsonschema."""
    try:
        import jsonschema
    except ImportError:
        return []
    if not SCHEMA_PATH.is_file():
        return []
    schema = json.loads(SCHEMA_PATH.read_text())
    validator = jsonschema.Draft202012Validator(schema)
    items = []
    for e in sorted(validator.iter_errors(desc), key=lambda e: list(e.absolute_path)):
        where = "/".join(str(p) for p in e.absolute_path) or "(top level)"
        items.append(f"{where}: {e.message}")
    return items
