"""The Operator Spec of a TISP operator: the model both generators read, and its checks.

An Operator Spec (operator_spec.json, written by the form) describes one operator. This module holds:

  - its fields (CustomOperator and the dataclasses it is made of), load_intake() and the upgrade of older specs;
  - check() / check_problems() / warning_problems(): every problem with the fields, each with the field it is about;
  - what both generators share: dtype tables, formula helpers (dim0 / dim1 per layout, state and circular formulas),
    variadic and template helpers, the TISP naming (tisp_names, library namespaces, default includes);
  - the values the form derives from a spec (form_state(), form_derived()).

master_json_generator.py turns an Operator Spec into the master JSON and tisp_kernel_generator.py into the TISP
node; operator_generator.py is the entry point that runs both. This module imports neither.

Every parameter's parameter_name is the Config / TunableParams field the generated node declares (its
ctor_field names only the struct), runtime parameter IDs follow the node's ParamId enum, and
codegen.tisp_class_full is the generated class, so the master JSON and the node agree by construction.

Uses the standard library only; jsonschema is used when installed to list the schema items still to be
completed.
"""

import ast
import copy
import dataclasses
import importlib.util
import json
import pathlib
import re
from dataclasses import dataclass, field
from typing import List, Optional, Union

from descriptors.descriptor_access import operator_files
from descriptors.descriptor_eval import FORMULA_FUNCS as _EVAL_FUNCS

from .vocabulary import CODE_LIBRARIES, kernel_layouts, LIBRARIES, library_rule, LIBRARY_GUI_GROUPS, NODE_ICONS, NODE_SHAPES

LIBRARY_INFO = {
    "audiolib": {"ns": "AUDIOLIB", "group": "audiolibNode", "common": '"TISP_AUDIOLIB_common.hpp"', "prefix": "AUDIOLIB"},
    "dsplib": {"ns": "DSPLIB", "group": "dsplibNode", "common": '"TISP_DSPLIB_common.hpp"', "prefix": "DSPLIB"},
    "fftlib": {"ns": "FFTLIB", "group": "fftlibNode", "common": '"TISP_FFTLIB_common.hpp"', "prefix": "FFTLIB"},
    "mathlib": {"ns": "MATHLIB", "group": "mathlibNode", "common": '"TISP_MATHLIB_common.hpp"', "prefix": "MATHLIB"},
    "misc": {"ns": "misc", "group": "miscNode", "common": '"../common/TISP_common.hpp"', "prefix": None},
    "custom": {"ns": "CUSTOM", "group": "customNode", "common": '"../common/TISP_common.hpp"', "prefix": None},
}
XLIBS = ("audiolib", "dsplib", "fftlib", "mathlib")
MAX_BUFS = 8  # kMaxSrcAddr / kMaxDstAddr in TISP_virtualOp.hpp


def tisp_names(raw):
    """Convert a user-entered name to the TISP (file token, class name) pair.

    'gain NCh' / 'GainNCh' / 'TISP_gainNCh' -> ('gainNCh', 'GainNCh'); 'mix_down' -> ('mixDown', 'MixDown');
    a leading acronym is lower-cased in the token only: 'FFT 1d batched' -> ('fft1dBatched', 'FFT1dBatched').
    """
    text = re.sub(r"^TISP_", "", (raw or "").strip(), flags=re.IGNORECASE)
    words = [w for w in re.split(r"[^A-Za-z0-9]+", text) if w]
    if not words:
        return "", ""
    first, rest = words[0], "".join(w[0].upper() + w[1:] for w in words[1:])
    run = re.match(r"[A-Z]*", first).group()
    if len(run) > 1 and len(first) > len(run) and first[len(run)].islower():
        run = run[:-1]  # 'FFTBatched': the last capital starts the next word
    if len(run) > 1:
        token = run.lower() + first[len(run):] + rest
    else:
        token = first[0].lower() + first[1:] + rest
    cls = first[0].upper() + first[1:] + rest
    return token, cls


def default_includes(comp, library, uses):
    """The node .cpp's includes when code.includes is empty (the form shows them as the editable default):
    the common header of each library the code uses, the node's header, and <cstdio> / <cstring>. A library's
    common header brings TISP_common.hpp (VirtualOp) and TISP_bufDesc.hpp; without a library both come directly."""
    ns = LIBRARY_INFO[library]["ns"]
    libs = [f'#include "TISP_{LIBRARY_INFO[u]["ns"]}_common.hpp"' if LIBRARY_INFO[u]["ns"] == ns
            else f'#include "../{LIBRARY_INFO[u]["ns"]}/TISP_{LIBRARY_INFO[u]["ns"]}_common.hpp"' for u in uses]
    return "\n".join((libs or ['#include "../common/TISP_common.hpp"', '#include "../common/TISP_bufDesc.hpp"']) +
                     [f"#include <TISP_{comp}.hpp>", "#include <cstdio>", "#include <cstring>"])


TOOL_DIR = pathlib.Path(__file__).resolve().parents[1]          # tools/tisp_registrator
REPO_ROOT = TOOL_DIR.parents[1]
OPERATORS_DIR = REPO_ROOT / "jsons"             # master JSONs: jsons/<NS>/<name>.json
SCHEMA_PATH = OPERATORS_DIR / "schemas" / "operator_v1.schema.json"
if not SCHEMA_PATH.is_file():
    alt_schema = TOOL_DIR / "data" / "schemas" / "operator_v1.schema.json"
    if alt_schema.is_file():
        SCHEMA_PATH = alt_schema
DATA_DIR = TOOL_DIR / "data"                                     # what the tool reads and writes
INTAKE_DIR = DATA_DIR / "operator_spec"                           # Operator Specs
DEFAULT_OUTPUT_DIR = DATA_DIR / "output"                         # drafts (--draft): master JSON, kernel spec, node
HTML_DIR = DATA_DIR / "html"                                     # node overviews of repository writes


def _load_dtype_tables():
    """descriptors/descriptor_dtype.py (the one dtype -> C++ table, free of TVM), loaded by path so the
    tool does not import the tisp package (and with it TVM)."""
    path = TOOL_DIR / "descriptors" / "descriptor_dtype.py"
    spec = importlib.util.spec_from_file_location("_tisp_descriptor_dtype", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


DTYPE_TABLES = _load_dtype_tables()
SIGNAL_DTYPES = tuple(DTYPE_TABLES.SIGNAL_DTYPES)
# Port dtype -> C++ element type the node is instantiated for (all ten signal dtypes).
NODE_TYPES = {d: DTYPE_TABLES.DTYPE_TO_CPP[d] for d in SIGNAL_DTYPES}

# gui.group: the signal-chain GUI palette groups the jsons descriptors use, offered first;
# a new group is any other name up to GUI_GROUP_MAX characters.
_STATIC_GUI_GROUPS = ("Delays", "Dynamics", "Filters", "Gains and Levels", "Matrix Operations", "Signal Routing",
                      "Transforms", "Utilities")


def _derive_gui_groups():
    """The static groups plus every gui.group a jsons descriptor uses, so the list never drifts."""
    found = set()
    for path in OPERATORS_DIR.glob("*/*.json"):
        try:
            group = (json.loads(path.read_text(encoding="utf-8")).get("gui") or {}).get("group")
        except (OSError, ValueError, AttributeError):
            continue
        if isinstance(group, str) and group.strip():
            found.add(group)
    return tuple(sorted(set(_STATIC_GUI_GROUPS) | found))


GUI_GROUPS = _derive_gui_groups()
GUI_GROUP_MAX = 40
LAYOUTS = ("interleaved", "planar")
DEVICES = ("AM62D", "AM275")
# Signal data types a port may take (master JSON tensor dtypes): every signal dtype, the four the older
# descriptors use first (they stay the default choices of an output's data type parameter).
PORT_DTYPES = ("int16", "int32", "float32", "float64",
               "int8", "uint8", "uint16", "uint32", "int64", "uint64")
assert set(PORT_DTYPES) == set(SIGNAL_DTYPES)
# An output's data type: input0's (same), a parameter's (type_convert's output_dtype, optionally limited by
# allowed_dtypes per input dtype), one fixed dtype, or a map input dtype -> output dtype (logicalComparator).
DTYPE_RELATIONS = ("same", "parameter", "fixed", "map")
# Parameter types of the TISP node constructors (tisp/includes/TISP_*.hpp), and the master JSON dtype each is
# stored as: the one with the same C++ type, so the descriptor matches the SDK exactly.
# - size_t -> uint32: the value is passed as a literal and widened by the compiler (size_t is 8 bytes on C7x;
#   only int32/uint32 constants reach the size formulas, descriptor_ops.py).
# - T -> float32: generic signal-type parameter (same as signal template type).
# - double -> float64: scalars and arrays alike (the schema's scalar_dtype_name has float64).
# - string -> string: a text parameter, a scalar only, a const char* field in the node (STRING_CPP; "const char*"
#   is accepted as a spelling of it). Its default is literal text: never evaluated as a formula, no min / max /
#   choices, and no size formula may name it.
STRING_TYPE = "string"
STRING_CPP = "const char*"
PARAM_TYPES = {"bool": "bool", "int8_t": "int8", "uint8_t": "uint8", "int16_t": "int16", "uint16_t": "uint16",
               "int32_t": "int32", "uint32_t": "uint32", "int64_t": "int64", "uint64_t": "uint64",
               "float": "float32", "double": "float64", "T": "float32", "TOut": "float32",
               STRING_TYPE: "string"}
SCALAR_TYPES = tuple(PARAM_TYPES)
INTEGER_RANGES = {"int8_t": (-2 ** 7, 2 ** 7 - 1), "uint8_t": (0, 2 ** 8 - 1),
                  "int16_t": (-2 ** 15, 2 ** 15 - 1), "uint16_t": (0, 2 ** 16 - 1),
                  "int32_t": (-2 ** 31, 2 ** 31 - 1), "uint32_t": (0, 2 ** 32 - 1),
                  "int64_t": (-2 ** 63, 2 ** 63 - 1), "uint64_t": (0, 2 ** 64 - 1)}
UNSIGNED_DTYPES = {"uint8": (0, 2 ** 8 - 1), "uint16": (0, 2 ** 16 - 1), "uint32": (0, 2 ** 32 - 1),
                   "uint64": (0, 2 ** 64 - 1)}
# An array of the node's template type T: follows the output port when template_output_only is
# set (table_source_row_col_selector's pTable), or the input port when the node takes float32
# and float64 (gain_nch's pGains).
INPUT_DTYPE = "signal_inputs[0].dtype"
OUTPUT_DTYPE = "signal_outputs[0].dtype"

_TEMPLATE_TYPE = re.compile(r"(T|TOut)([0-9]*)\Z")


def is_template_type(ptype):
    """Whether ptype names a template parameter: T, T<k>, TOut or TOut<k>."""
    return isinstance(ptype, str) and _TEMPLATE_TYPE.match(ptype) is not None


def config_templated(op):
    """Whether the node's Config struct is a class template (Config<...>): the flag, or a Config field typed by a
    template parameter (T, T<k>, TOut, TOut<k>). TVM codegen names it Config<T> when its fields use only T, else
    with the class's full template list (as TunableParams)."""
    return bool(op.config_templated) or any(is_template_type(p.type) for p in op.build_time_params)


def _template_type_ports(op):
    """{C++ template name: master JSON dtype of its port} for every template parameter of the node: T, T<k> of the
    template inputs (signal_inputs[k].dtype) and TOut, TOut<k> of the templated outputs (signal_outputs[k].dtype)."""
    names = {}
    for k in template_inputs(op):
        names[input_type_name(op, k)] = f"signal_inputs[{k}].dtype"
    for k in out_dtype_plan(op)["templates"]:
        names[_out_type_name(op, k)] = f"signal_outputs[{k}].dtype"
    return names


# Scalar dtypes a scalar parameter's dtype map may name (the schema's scalar_dtype_name, minus string).
SCALAR_DTYPE_NAMES = tuple(d for d in DTYPE_TABLES.SCALAR_PARAM_DTYPES if d != "string")


def identity_dtype_map(dtypes):
    """The dtype map of a scalar that has its port's own dtype: each dtype to itself (float64 to float64)."""
    return {d: d for d in dtypes}


def scalar_dtype(p, op):
    """A scalar parameter's master JSON dtype: an explicit dtype map (dtype_map_spec) wins; else the fixed dtype of
    its C++ type, or for Same as Input / Output k (T, T<k>, TOut, TOut<k>) the port reference an array of that
    type gets."""
    if p.dtype_map_spec:
        return copy.deepcopy(p.dtype_map_spec)
    return array_dtype(p, op) if is_template_type(p.type) else PARAM_TYPES[p.type]


def array_dtype(p, op):
    """An array parameter's master JSON dtype. T<k> / TOut<k> follow signal_inputs[k] / signal_outputs[k].
    TOut follows the first templated output; T follows the primary template input when it takes float32 and
    float64 (or the templated output when template_output_only is set); otherwise its fixed dtype."""
    if p.dtype_map_spec:        # keyed by another scalar param's value (a delay array by delayUnit)
        return copy.deepcopy(p.dtype_map_spec)
    t = dtype_plan(op)["primary"]
    template_dtype = f"signal_inputs[{t}].dtype"
    m = _TEMPLATE_TYPE.match(p.type)
    if m and m.group(2):
        return (f"signal_outputs[{m.group(2)}].dtype" if m.group(1) == "TOut"
                else f"signal_inputs[{m.group(2)}].dtype")
    templates = out_dtype_plan(op)["templates"]
    out_dtype = f"signal_outputs[{templates[0]}].dtype" if templates else None      # OUTPUT_DTYPE for output 0
    if p.type == "TOut":
        return out_dtype if out_dtype else template_dtype
    if p.type == "T":
        if template_output_only(op) and out_dtype:
            return out_dtype
        floats = {d for d in (op.inputs[t].dtypes if op.inputs else []) if d in ("float32", "float64")}
        if len(floats) > 1 or is_whole_template(op, p):     # a whole-number scalar (dropdown) follows its input
            return template_dtype
    return PARAM_TYPES[p.type]


# Types a coefficient array (embedded_params) may have: the SDK's array arguments are
# T* (float), int32_t* and uint32_t*. size_t is 8 bytes on C7x, so a size_t array
# would not match a uint32 buffer; no TISP constructor takes one. T<k> / TOut<k> (the node's other
# template parameters) are valid per operator, see _template_type_ports.
ARRAY_TYPES = ("int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t", "int64_t", "uint64_t",
               "float", "double", "T", "TOut")
# Unsigned values outside this range fail in relay.const with an OverflowError, so the
# range is written as constraints and checked when the signal chain is compiled.
UINT32_RANGE = {"min": 0, "max": 4294967295}
# The largest float. A number rounds to it (or past it, to infinity) within half its spacing, 2 ** 103.
FLT_MAX = 3.4028234663852886e+38
# The SoC buffer alignments (tisp/common/descriptor_soc.py soc_alignment, every SoC 32 bytes today): a formula
# writes the SoC's as soc_alignment, never as its number, so it follows a SoC with another alignment.
SOC_ALIGNMENTS = (32,)
# The SoC's smallest circular-addressing block (soc_circular_alignment, 512 bytes): a circular buffer is
# max(soc_circular_alignment, pow2_ceil(bytes)), sized and aligned, never max(512, ...).
SOC_CIRCULAR_ALIGNMENTS = (512,)
FLT_HALF_ULP = 2.0 ** 103
SCALAR_WIDGETS = ("slider", "dropdown", "text_input", "textbox", "number", "checkbox", "vertical_slider", "knob",
                  "xy_pad", "polar_pad", "toggle", "radio", "counter", "level_meter")
# file_picker: the values from a .csv file; vertical_slider, knob, level_meter: one control per element side by side
ARRAY_WIDGETS = ("table", "dropdown", "slider", "checkbox", "file_picker", "vertical_slider", "knob", "toggle", "radio", "counter",
                 "level_meter")
# Widgets the GUI draws over min..max: they need both (else the GUI falls back to its usual widget)
RANGE_WIDGETS = ("vertical_slider", "knob", "xy_pad", "polar_pad", "counter", "level_meter")
# Widgets that take gui.step (drag / arrow-key / -,+ increment)
STEP_WIDGETS = ("slider", "vertical_slider", "knob", "xy_pad", "polar_pad", "counter")
# Widgets whose values are the parameter's enum (choices); a toggle takes exactly two
CHOICE_WIDGETS = ("dropdown", "checkbox", "toggle", "radio")
XY_AXES = ("x", "y")
POLAR_SPAN = 360                        # a polar_pad's max - min, at most (degrees)
# Parameter types a dropdown may offer: whole-number choices, stored as enum keys.
DROPDOWN_TYPES = ("int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t", "int64_t", "uint64_t",
                  "bool")
# Icon drawn on every generated node (gui.iconWidget), until the intake asks for one.
NODE_ICON = "sineWave"
# Names a size or shape formula may use besides input 1's axis names and the
# config parameters (tisp/common/descriptor_eval.py allows max(), min(), align_up() and pow2_ceil()).
# vec_ele_count pads a dimension to whole vector fetches: align_up(dim0, vec_ele_count);
# is_interleaved (the node's layout, 1 or 0) lets a size differ by layout.
# in{k}_dtype_size: the element size of what input k receives (k from 0); dtype_size is the first template input's.
# out{k}_dtype_size: likewise for output k (several static outputs); out_dtype_size is output 0's.
FORMULA_NAMES = {"dim0", "dim1", "out_dim0", "out_dim1", "dtype_size", "out_dtype_size", "soc_alignment",
                 "soc_circular_alignment", "vec_size_bytes", "vec_ele_count", "is_interleaved",
                 *(f"in{k}_dtype_size" for k in range(8)), *(f"out{k}_dtype_size" for k in range(8))}
# The input's planned row stride, for an output pitch that keeps it (router passes rows through).
INPUT_PITCH = "input_pitch"
# Axis names used in shape_spec for an axis given as a fixed number: a literal in an
# input shape_spec would be read as a computed axis by the type relation.
DEFAULT_AXES = ("num_channels", "num_samples")
# The functions a formula may call: descriptors.descriptor_eval.FORMULA_FUNCS, the one list
FORMULA_FUNCS = frozenset(_EVAL_FUNCS)
# The runtime parameter a ticked Bypass adds, always ID 0 (CustomOperator.bypass).
BYPASS_PARAM = "bypassMode"
# A variadic port (as concat's inputs, split's outputs): its stream count, a construction
# constant the Python API infers from the streams; and a variadic output's per-stream
# extents along the axis it splits, a config param the type relation reads (they must add
# up to the input's extent on that axis). Either axis may vary per stream.
VARIADIC_COUNT = {"inputs": "num_inputs", "outputs": "num_outputs"}
STREAM_AXES = ("channels", "samples")       # the intake's names for the two axes, in axis_names() order
VARIADIC_LISTS = {"channels": "out_channels_list", "samples": "out_samples_list"}
VARIADIC_LIST_NAMES = {"channels": "Output Channel List", "samples": "Output Sample List"}
MAX_STREAMS = MAX_BUFS
MIN_STREAMS = 1                 # a multi-stream port may have one stream: TISP concat and split take 1 to 8

IDENTIFIER = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")

# The TISP node constructor template: (parameter_name, source) of each argument, in
# constructor order (tisp/codegen/tisp_constructor_arg_resolver.py). A node takes only
# those it uses (_constructor_args): states, scratch and parameter structs when it has them.
CONSTRUCTOR_ARGS = [
    ("inputs", "input_bufdescs"), ("outputs", "output_bufdescs"), ("states", "state_bufdescs"),
    ("scratch", "scratch"), ("scratch_bytes", "scratch_bytes"),
    ("build_params", "build_params"), ("tunable_params", "tunable_params"),
    ("node_name", "node_name"), ("node_id", "node_id"), ("error_ctx", "error_context"),
]


@dataclass
class InputPort:
    name: Optional[str] = None              # None: input0, input1, ... by position
    description: str = ""                   # the master JSON port description and the node's docs
    # Each axis is a name (variable, set by the signal chain) or a number (fixed).
    channels: Union[str, int] = "num_channels"
    block_size: Union[str, int] = "num_samples"
    dtypes: List[str] = field(default_factory=lambda: ["float32"])  # int16, int32, float32, float64
    # Layout-free axes: shape_spec is {"dims": [block_size, channels]}, the same [height, width] in every layout
    dims: bool = False
    # Variadic: the port takes MIN_STREAMS to MAX_STREAMS streams (num_inputs, set by how many are
    # connected), as concat's input does. The only input then. stream_axis: the axis whose
    # extent differs from stream to stream ("channels" as concat's, written <channels>[i],
    # or "samples"); None when every stream has the same shape.
    variadic: bool = False
    stream_axis: Optional[str] = None
    count_param: Optional[str] = None
    # Its buffer policy (memory.input, or its entry of the list with several inputs), over its own axes
    size_formula: Optional[str] = None
    pitch_formula: Optional[str] = None
    # The key its planned row pitch goes by (memory.input pitch_key); None: in_pitch_bytes / in<k>_pitch_bytes.
    # Kept from an imported master JSON, which may name it otherwise.
    pitch_key: Optional[str] = None
    # Where the input's C++ type comes from: "template" (its own template parameter T, T1, ...), "same:<j>" (the
    # template parameter of input j, 0-based) or "fixed" (its one data type). None: derived (_dtype_plan).
    dtype_source: Optional[str] = None

    def axis_names(self):
        """The (channel, sample) names used in formulas: a computed axis (a formula, below) is the default name."""
        return tuple(v if isinstance(v, str) and (IDENTIFIER.match(v) or is_literal_axis(v)) else d
                     for v, d in ((self.channels, DEFAULT_AXES[0]), (self.block_size, DEFAULT_AXES[1])))

    def shape_axes(self):
        """The (channel, sample) axes as shape_spec writes them: a name, or a computed axis's formula
        (ifftr1dBatched's spectrum width "2 * fft_size if in_mode == 1 else fft_size + 2")."""
        return tuple(v if isinstance(v, str) else d
                     for v, d in ((self.channels, DEFAULT_AXES[0]), (self.block_size, DEFAULT_AXES[1])))


@dataclass
class OutputPort:
    name: Optional[str] = None              # None: output0, output1, ... by position
    description: str = ""
    # same_as_input: channels and block size follow an input (True or 1 for input0, 2 for input1, etc.).
    # The intake JSON repeats the referenced input's values here; they must then match that input.
    same_as_input: Union[bool, int, str] = True
    channels: Union[str, int] = "same"      # "same", "sum" (variadic input), a number, or a formula
    block_size: Union[str, int] = "same"
    # The output's data type (master JSON signal_outputs dtype): "same" (input0's, relation same) or
    # "parameter" (type_convert's: set by the parameter dtype_parameter, a dropdown of dtype_choices
    # defaulting to dtype_default), "fixed" (always dtype_fixed) or "map" (dtype_map: input dtype -> output
    # dtype). The node then takes it as a second template type, TOut.
    dtype_relation: str = "same"
    dtype_fixed: Optional[str] = None
    dtype_map: Optional[dict] = None
    # "parameter" only: the output dtypes allowed per input dtype ({in: [out, ...]}, the node's instantiations)
    dtype_allowed: Optional[dict] = None
    dtype_parameter: Optional[str] = None
    # The dropdown's choices: data types, or {data type: label} (type_convert's float64=double); default: every port data type
    dtype_choices: Union[List[str], dict, None] = None
    dtype_default: Optional[str] = None         # default: the first choice
    dtype_description: str = ""                 # the parameter's description (default: "Data type of <output>.")
    dtype_display_name: str = ""                # the parameter's master JSON name (default: dtype_parameter)
    unspecified_dtype: Optional[dict] = None
    # Where the output's C++ type comes from (set on any output: every output then states it): "template" (its
    # own template parameter TOut, TOut1, ...: the first is TOut, the others TOut<output index>), "same:<j>" (the
    # template parameter of output j, 0-based) or "fixed" (its one data type, dtype_fixed). None: derived (_out_dtype_plan).
    dtype_source: Optional[str] = None
    # Relation "same" only: the output has the data type of input k (0-based) instead of the template input's (T).
    # Written as the master JSON dtype's "index" (left out when k is the template input). Independent of
    # same_as_input, which sets the shape.
    dtype_input: Optional[int] = None
    # Variadic: the port gives MIN_STREAMS to MAX_STREAMS streams (num_outputs) that divide input0's
    # split_axis between them (out_<axis>_list, else evenly), as split's output divides the
    # channels. Each stream keeps input0's other axis and data types; channels and
    # block_size are unused.
    variadic: bool = False
    split_axis: str = "channels"
    count_param: Optional[str] = None
    # Layout-free axes: shape_spec is {"dims": [block_size, channels]}, the same [height, width] in every layout
    # (no axis swap), so an expression may use is_interleaved (1 or 0) to pick the extent per layout, as
    # peak_absolute_value's single row. Default: interleaved [samples, channels] / planar [channels, samples].
    dims: bool = False
    # Its buffer policy (memory.output, or its entry of the list with several outputs), over its own axes
    size_formula: Optional[str] = None
    pitch_formula: Optional[str] = None
    # The key its planned row pitch goes by (memory.output pitch_key); None: out_pitch_bytes / out<k>_pitch_bytes
    pitch_key: Optional[str] = None


@dataclass
class State:
    name: str
    # Bytes, or a byte formula, written rows * row_length * dtype_size: the node receives
    # the state as that many rows of that many elements (tisp.common.state_shape), e.g.
    # num_channels * dtype_size is one row of one value per channel. A size in another
    # form (padded: align_up(num_channels * dtype_size, 64)) is one row of size / dtype_size.
    size: Union[str, int, None] = None
    # Byte alignment: soc_alignment (the SoC's, the default), or a number or formula when the state
    # needs more. Of a circular state, the alignment when it is not circular (circular below).
    alignment: Union[str, int, None] = None
    # A ring buffer the kernel reads with C7x streaming-engine circular addressing (delay_n_channel
    # mode 1): True (always circular), or the condition it is circular under ("mode == 1"). Each row
    # of size becomes a circular block (state_formulas); size and alignment stay the plain ones.
    circular: Union[bool, str, None] = None
    # The circular case's own size and alignment, when not circular_formulas(size)
    circular_size: Union[str, int, None] = None
    circular_alignment: Union[str, int, None] = None
    # False for a buffer the kernel computes rather than history (balanceFader's gains, written by its set
    # call): the node's reset (cleanInternalBuffers) and leaving bypass then keep its values
    clear_on_reset: bool = True
    # Where the buffer lives: None or "l2" (rotates through L2), or "ddr", kept in DDR (.ddr_state) outside L2
    # rotation, as delay_dru's ring
    residence: Optional[str] = None
    description: str = ""                   # the master JSON description (default: the name) and the node's docs


@dataclass
class Parameter:
    # The parameter name (master JSON parameter_name): the TISP struct field it sets (filterSize, pCoeffs)
    name: str
    type: str                               # "int32_t", "uint32_t", "size_t", "float" or "bool"
    value: Union[int, float, bool, List[Union[int, float]], None] = None
    gui_widget: Optional[str] = None        # scalar: slider/dropdown/number/checkbox; array: table/checkbox
    array: bool = False                     # coefficient array (embedded_params)
    # Arrays only: element count, or a formula; or its axes, comma separated ("num_coeff_channels,
    # num_taps"). An axis name nothing else defines is the array's own, read from its tensor (_own_axes).
    size: Union[str, int, None] = None
    tooltip: str = ""                       # GUI tooltip (the master JSON's only parameter text; default: the name)
    # Dropdown choices, value -> label (e.g. {"0": "Normal", "1": "Bypass"}): the master
    # JSON enum. Required for a dropdown, except a bool one (default false/true).
    choices: Optional[dict] = None
    # Allowed range (inclusive), optional: the master JSON constraints, and the node's
    # range check in its constructor and setParams.
    min: Union[int, float, None] = None
    max: Union[int, float, None] = None
    # Slider only, optional: the slider's step (gui.step), e.g. 0.1; a whole number for an integer type.
    step: Union[int, float, None] = None
    file_type: Optional[str] = None
    placeholder: Optional[str] = None
    precision: Optional[int] = None         # optional: decimal places the GUI shows (gui.precision)
    # xy_pad: the pad's name (the same on its two parameters) and this parameter's axis, "x" or "y";
    # optional: zone labels [min end, max end], and on the x parameter corner boxes (xy_corners; needs
    # xy_labels on both axes)
    xy_pad: Optional[str] = None
    xy_axis: Optional[str] = None
    xy_labels: Optional[List[str]] = None
    xy_corners: Optional[bool] = None
    polar_targets: Optional[dict] = None    # polar_pad, optional: snap targets, name -> angle in degrees
    # Optional GUI settings the schema lists (param_gui): a table's column headings, the per-stage controls and
    # grouping headings above a staged coefficient table (cascade_biquad), and the GUI-side checks on entered values
    gui_columns: Optional[List[str]] = None
    gui_stage_configs: Optional[List[dict]] = None
    gui_grouping: Optional[dict] = None
    gui_validate: Optional[List[dict]] = None
    # Arrays only, optional: the rewrite (tisp.common.descriptor_coeff_layout.KERNEL_COEFF_LAYOUTS) that turns
    # the array a signal chain supplies into the layout the kernel reads (master JSON kernel_layout)
    kernel_layout: Optional[str] = None
    # Scalars only, optional: a templated master dtype {"mode": "map", ...} (the form's Dtype source);
    # `type` then shows an integer candidate of its dtype_map
    dtype_map_spec: Optional[dict] = None
    is_variadic_count: Optional[str] = None # "inputs" or "outputs"
    # Config only. Codegen: no Relay argument or GUI; codegen sets the node's Config field (its
    # name) from value alone, a literal or a formula (fir's enableMMA: false, coeffPitchBytes:
    # filterSize * dtype_size). The master JSON lists it in codegen_params.
    codegen: bool = False
    # Its master JSON name, shown in the GUI ("Filter Coefficients"); default: name (a codegen value's: Title Case)
    display_name: str = ""
    # Config scalar only: a constant that only shapes the streams (an output's channel count, an array's
    # axis): the node's Config has no field for it, so the master JSON gives it no ctor_field.
    shape_only: bool = False
    # A variadic stream count only: the tooltip of the stream list that sets it (split's out_channels_list)
    list_description: str = ""
    # Optional, scalar only: gui.conditional_disable, {"when_value": <value or list of values>, "disable_params":
    # [other parameter names]}; the GUI greys those out while this parameter has that value. A list of such
    # entries is allowed too. bypassMode's own entry is still written automatically (see build()).
    conditional_disable: Union[dict, List[dict], None] = None


# The C++ types of a codegen value's Config field.
CODEGEN_VALUE_TYPES = ("bool", "int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t", "int64_t",
                       "uint64_t", "size_t", "float")


@dataclass
class CodegenValue:
    """A config parameter marked codegen: a Config field codegen sets from its value (fir's
    enableMMA, coeffPitchBytes), the master JSON codegen_params entry {parameter_name: name, value, ctor_field}."""
    name: str
    # A literal (false, 0) or a formula over the formula names, config parameters, axis names and
    # <array>_size / <array>_ndim ("num_taps * dtype_size", "num_coeff_channels == dim0 and dim0 > 1").
    value: Union[str, int, float, bool, None] = None
    type: str = "size_t"                    # the field's C++ type (CODEGEN_VALUE_TYPES); the field is name
    description: str = ""
    array: bool = False                     # an array cannot be codegen (check reports it)
    display_name: str = ""                  # its master JSON name (default: name in Title Case)


@dataclass
class NodeGui:
    # Palette group (GUI_GROUPS), e.g. Filters. The node's shape comes from its port counts
    # (_node_shape), its tooltip is the operator description and its icon icon_widget.
    group: str = "Utilities"
    icon_widget: str = ""
    shape_widget: str = ""
    icon_file: str = ""


@dataclass
class Code:
    includes: str = ""                      # the .cpp's includes and file-level code, before the namespace;
                                            # empty: the default (tisp_kernel_generator.default_includes)
    construction_code: str = ""             # constructor, after validation
    execute_code: str = ""                  # body of exec()
    apply_params_code: str = ""             # the kernel's set call (applyTunableParams); setParams then stages a set
    uses: List[str] = field(default_factory=list)   # libraries the code calls (CODE_LIBRARIES)


@dataclass
class LibraryGeneration:
    lib_files: dict = field(default_factory=dict)   # device -> library path(s)
    header_paths: list = field(default_factory=list)  # include paths (list of str)
    host_build: bool = False
    host_lib: str = ""
    host_lib_files: dict = field(default_factory=dict)  # device -> host library path(s)


@dataclass
class CustomOperator:
    name: str
    id: int
    library: str
    supported_layouts: List[str]
    display_name: str = ""
    supported_socs: List[str] = field(default_factory=list)
    description: str = ""
    doc_path: str = ""
    uses_fft: bool = False   # a non-fftlib kernel that builds FFT nodes (an fftlib one is always true, a custom one false)
    uses_handle: bool = True   # false: a custom library node without a kernel handle (an SDK library one always has it)
    default_layout: Optional[str] = None
    supported_devices: List[str] = field(default_factory=list)
    inputs: List[InputPort] = field(default_factory=lambda: [InputPort()])
    outputs: List[OutputPort] = field(default_factory=lambda: [OutputPort()])
    states: List[State] = field(default_factory=list)
    scratch: Union[str, int, None] = None
    scratch_description: str = ""
    build_time_params: List[Parameter] = field(default_factory=list)
    # Bypass: the first runtime parameter (ID 0) is bypassMode, as on the SDK's audio nodes:
    # 1 copies the input to the output instead of running exec() code (see _bypass_param).
    bypass: bool = False
    # The Bypass parameter's description and tooltip when not the standard text (see _bypass_param)
    bypass_description: str = ""
    # In place: the output buffer IS the input buffer (master JSON memory.inplace). One input and one output of the
    # same shape and data type, no output buffer policy, no scratch; states (memory.persistent) are the only memory the
    # node owns. The node reads and writes its states and never changes the signal data.
    inplace: bool = False
    # The node's template type comes from its output alone (table_source_row_col_selector: TOut), not
    # from input 1 too; needs a data type that follows a parameter or map on the output
    template_output_only: bool = False
    # The SDK's <Class>Config is itself a class template (GainOffsetConfig<T>), so codegen names it with <T>
    config_templated: bool = False
    # Which input (0-based) supplies the C++ template type T (codegen.template_from = signal_inputs[k].dtype);
    # every other input shares its data types or is one fixed type
    template_input: int = 0
    runtime_params: List[Parameter] = field(default_factory=list)
    gui: NodeGui = field(default_factory=NodeGui)
    code: Optional[Code] = None
    library_generation: Optional[LibraryGeneration] = None
    # The pyeval reference, as the master JSON's tvm.pyeval: {"model", "args"} (jsons/docs/master_json_reference.md,
    # section 10). None: the operator has no pyeval yet (no tvm.pyeval).
    pyeval: Optional[dict] = None
    # The unit-test cases from the TISP SDK's case table, as the master JSON's test.sdk_cases:
    # {"csv", "where", "import", "config"} (section 13; config.case_id names the row's ID). None: no SDK cases.
    sdk_cases: Optional[dict] = None
    # The master JSON's `shape_helpers` {"computed": {axis: formula}, "allowed": {axis: [expression, ...]}}
    # (docs/master_json_reference.md, section 3); what an import finds there beyond each array's own axis
    # is what the form's Shape helpers section edits (an import leaves out the ones built automatically). An array's own
    # computed axis and its `allowed` are added on top when the master JSON is built. None: the operator has none.
    shape_helpers: Optional[dict] = None
    # The signal chain generator's blocks, the master JSON's test.tolerance and test.signal_chain (section 13): the
    # Testing section's Signal chain tests fields. `tolerance` {lsb, scale_param} is the tolerance
    # of chains with integer I/O (not the sdk_cases `tolerance`); `signal_chain` holds only `values`. Keys left
    # out take the defaults; None: all defaults (tolerance_block, signal_chain_block).
    tolerance: Optional[dict] = None
    signal_chain: Optional[dict] = None
    # The node reads its layout as a parameter (is_interleaved, a config param every layout-aware SDK node
    # declares): None when it does not, else {} or {"default": 0 | 1, "description": str, "tooltip": str}
    # over the canonical template (_layout_param). The labels are fixed: 0 = Planar, 1 = Interleaved.
    layout_param: Union[dict, bool, None] = None    # False: none, whatever the shapes (an imported layout-free descriptor)
    # The config parameters marked codegen, out of build_time_params (__post_init__)
    codegen_values: List[CodegenValue] = field(default_factory=list, init=False)

    def __post_init__(self):
        if not self.supported_devices and self.supported_socs:
            self.supported_devices = list(self.supported_socs)
        elif not self.supported_socs and self.supported_devices:
            self.supported_socs = list(self.supported_devices)
        if self.gui is None:
            self.gui = NodeGui()
        self.codegen_values = [CodegenValue(name=p.name, value=p.value, type=p.type,
                                            description=p.tooltip, array=p.array, display_name=p.display_name)
                               for p in self.build_time_params if p.codegen]
        # Where each sits in the Operator Spec's build_time_params, for the fields check_problems names
        self.build_fields = [k for k, p in enumerate(self.build_time_params) if not p.codegen]
        self.codegen_fields = [k for k, p in enumerate(self.build_time_params) if p.codegen]
        self.build_time_params = [p for p in self.build_time_params if not p.codegen]
        _normalize_formulas(self)
        for p in (*self.build_time_params, *self.runtime_params):
            if _is_string_type(p.type):
                p.type = STRING_TYPE        # "const char*" is the same type
        for prefix, ports in (("input", self.inputs), ("output", self.outputs)):
            for i, port in enumerate(ports):
                if not port.name:
                    port.name = f"{prefix}{i}"


class IntakeError(ValueError):
    """The intake fields have errors; .errors lists every one."""

    def __init__(self, errors):
        super().__init__("\n".join(errors))
        self.errors = errors


PER_STREAM_HINT = ("has one value per input stream; use the stream count, the sample axis, "
                   "config parameters or a number")

# Friendlier formula spellings, written to the master JSON in Python syntax (friendly_formula):
# if(c, x, y), &&, ||, ! and keywords / functions in any case (IF, MAX, And).
_FRIENDLY_WORDS = re.compile(r"\b(max|min|align_up|pow2_ceil|if|else|and|or|not)\b", re.I)
_IF_CALL = re.compile(r"(?<![\w.])if\s*\(")


def friendly_formula(formula):
    """formula in Python syntax: if(c, x, y) -> (x if c else y), && / || / ! -> and / or / not,
    keywords and functions lower case. Other text, and a non-string, is returned as it is."""
    if not isinstance(formula, str):
        return formula
    src = _FRIENDLY_WORDS.sub(lambda m: m.group(1).lower(), formula)
    src = src.replace("&&", " and ").replace("||", " or ")
    src = re.sub(r"!(?!=)", " not ", src)
    src = _if_calls(src)
    return formula if src == formula else " ".join(src.split())


def _if_calls(src):
    """Each if(c, x, y) in src as (x if c else y); an if( without three arguments is left as it is."""
    out, i = [], 0
    while True:
        m = _IF_CALL.search(src, i)
        if not m:
            return "".join(out) + src[i:]
        depth, j, args, start = 1, m.end(), [], m.end()
        while j < len(src) and depth:
            ch = src[j]
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
            elif ch == "," and depth == 1:
                args.append(src[start:j])
                start = j + 1
            j += 1
        if depth or len(args) != 2:         # unbalanced, or not if(c, x, y): leave it to the parser
            out.append(src[i:m.end()])
            i = m.end()
            continue
        args.append(src[start:j - 1])
        c, x, y = (_if_calls(a).strip() for a in args)
        out.append(src[i:m.start()] + f"({x} if {c} else {y})")
        i = j


def _normalize_formulas(op):
    """Every formula field of op in Python syntax (friendly_formula)."""
    for port in op.inputs:
        port.size_formula, port.pitch_formula = friendly_formula(port.size_formula), friendly_formula(port.pitch_formula)
        port.channels, port.block_size = (friendly_formula(v) if _is_axis_formula(v) else v
                                          for v in (port.channels, port.block_size))
    for port in op.outputs:
        for k in ("channels", "block_size", "size_formula", "pitch_formula"):
            setattr(port, k, friendly_formula(getattr(port, k)))
    for st in op.states:
        st.size, st.alignment = friendly_formula(st.size), friendly_formula(st.alignment)
        if isinstance(st.circular, str):
            st.circular = friendly_formula(st.circular)
        st.circular_size, st.circular_alignment = friendly_formula(st.circular_size), friendly_formula(st.circular_alignment)
    op.scratch = friendly_formula(op.scratch)
    for cv in op.codegen_values:
        cv.value = friendly_formula(cv.value)
    for q in op.build_time_params + op.runtime_params:
        q.size = friendly_formula(q.size)


# Comparisons a formula's condition may use (TVM evaluates formulas as Python; the node's
# checks get them as C++).
_COMPARISONS = (ast.Eq, ast.NotEq, ast.Lt, ast.LtE, ast.Gt, ast.GtE)

_CODE_BODY_FIELDS = ("construction_code", "execute_code", "apply_params_code")   # pasted inside a function body
_CODE_NOISE = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)


def _code_body_problem(text):
    """Why a code snippet pasted inside a node function body would break the generated file, or None: braces that
    do not balance (comments and string/char literals ignored) or explicit instantiations, which the generator
    writes itself, one per data type."""
    code = _CODE_NOISE.sub(" ", text or "")
    depth = 0
    for ch in code:
        depth += {"{": 1, "}": -1}.get(ch, 0)
        if depth < 0:
            return "closes a brace it did not open (the generator closes the function itself)"
    if depth:
        return f"leaves {depth} brace(s) open"
    if re.search(r"\btemplate\s+class\b", code):
        return "has 'template class' lines; leave them out, the generator instantiates the node for each data type"
    return None


def has_handle(op):
    """Whether the node declares the kernel handle `_handle`: an SDK library node always does; a custom library node
    unless the spec turns it off (uses_handle false) and names no library its code calls (code.uses)."""
    return library_rule(op.library, "uses_own_library") or op.uses_handle is True or bool(op.code and op.code.uses)


_DIGIT_SEPARATED = re.compile(r"\b\d\w*(?:'\w+)+")      # 1'000: its quote opens no char literal
_HANDLE_NAME = re.compile(r"(\bthis\s*->\s*)?((?:\.|->)\s*)?\b_handle\b")   # group 2: a member of another object
# A declaration at the start of a statement: a type, then _handle (`char *_handle = ...`), not `else _handle = ...`
_HANDLE_DECLARED = re.compile(r"(?:^|[;{}])\s*(?!(?:return|else|delete|throw|case|goto|do)\b)"
                              r"[A-Za-z_:][\w:<>,\s]*[\s*&]_handle\s*[=;\[{(]")


def _code_text(text):
    """A code snippet without its comments and string/char literals."""
    return _CODE_NOISE.sub(" ", _DIGIT_SEPARATED.sub("0", text or ""))


def _names_handle(text):
    """Whether a code snippet names `_handle`, other than as a member of another object (ctx._handle)."""
    return any(not m[2] for m in _HANDLE_NAME.finditer(_code_text(text)))


def _declares_handle(text):
    """Whether a code snippet declares its own variable `_handle`."""
    return _HANDLE_DECLARED.search(_code_text(text)) is not None


def _formula_problem(formula, names, per_stream=()):
    """Return why formula is not an allowed size/shape formula, or None. per_stream: names
    that exist but hold one value per stream (see _per_stream_names)."""
    try:
        tree = ast.parse(str(friendly_formula(formula)), mode="eval")
    except SyntaxError:
        return "is not a valid expression"
    allowed_ops = (ast.Add, ast.Sub, ast.Mult, ast.Div, ast.FloorDiv, ast.Mod, ast.USub, ast.UAdd, ast.Not)
    for node in ast.walk(tree):
        # A conditional, "a if cond else b", whose condition is a name or one comparison
        # (as cascade_biquad's state rows: num_stages * (4 if biquad_form == 1 else 2)).
        if isinstance(node, ast.Compare):
            if len(node.ops) > 1:
                return "chains comparisons; compare two values at a time"
            if not isinstance(node.ops[0], _COMPARISONS):
                return f"uses operator {type(node.ops[0]).__name__}"
            continue
        # Conditions combine with and / or / not, e.g. 4 if mode == 1 and num_taps > 8 else 2.
        if isinstance(node, (ast.IfExp, ast.cmpop, ast.BoolOp, ast.boolop)):
            continue
        if isinstance(node, ast.Name):
            if node.id in per_stream:
                return f"uses '{node.id}', which {PER_STREAM_HINT}"
            if node.id not in names and node.id not in FORMULA_FUNCS:
                return f"uses unknown name '{node.id}'"
        elif isinstance(node, ast.Call):
            if not (isinstance(node.func, ast.Name) and node.func.id in FORMULA_FUNCS):
                return "calls a function other than max(), min(), align_up() or pow2_ceil()"
        elif isinstance(node, ast.Constant):
            if isinstance(node.value, bool) or not isinstance(node.value, (int, float)):
                return "contains a non-numeric constant"
        elif isinstance(node, (ast.BinOp, ast.UnaryOp)):
            if not isinstance(node.op, allowed_ops):
                return f"uses operator {type(node.op).__name__}"
        elif not isinstance(node, (ast.Expression, ast.Load, ast.operator, ast.unaryop)):
            return f"uses {type(node).__name__}, which is not allowed"
    return None


# master JSON over dim0/dim1, which name different axes in each layout. A formula is rewritten
# for every supported layout; when one text serves every layout it is written once, else as
# "<interleaved> if is_interleaved else <planar>". intake_from_master reads them back
# (and imports a master JSON the other way round).

def _tree(node):
    """A formula's ast as a plain tree of dicts ({"t": "bin", "op": "Mult", "left": ..., "right": ...})."""
    if isinstance(node, ast.Expression):
        return _tree(node.body)
    if isinstance(node, ast.Constant):
        return {"t": "num", "value": node.value, "int": isinstance(node.value, int)}
    if isinstance(node, ast.Name):
        return {"t": "name", "id": node.id}
    if isinstance(node, ast.BinOp):
        return {"t": "bin", "op": type(node.op).__name__, "left": _tree(node.left), "right": _tree(node.right)}
    if isinstance(node, ast.UnaryOp):
        return {"t": "unary", "op": type(node.op).__name__, "operand": _tree(node.operand)}
    if isinstance(node, ast.Call):
        return {"t": "call", "func": _tree(node.func), "args": [_tree(a) for a in node.args]}
    if isinstance(node, ast.Compare):
        return {"t": "cmp", "left": _tree(node.left), "ops": [type(o).__name__ for o in node.ops],
                "comparators": [_tree(c) for c in node.comparators]}
    if isinstance(node, ast.IfExp):
        return {"t": "ifexp", "test": _tree(node.test), "body": _tree(node.body), "orelse": _tree(node.orelse)}
    if isinstance(node, ast.BoolOp):
        return {"t": "boolop", "op": type(node.op).__name__, "values": [_tree(v) for v in node.values]}
    raise ValueError(type(node).__name__)


def _num(value):
    return {"t": "num", "value": value, "int": True}


_CMP_FN = {"Eq": lambda a, b: a == b, "NotEq": lambda a, b: a != b, "Lt": lambda a, b: a < b,
           "LtE": lambda a, b: a <= b, "Gt": lambda a, b: a > b, "GtE": lambda a, b: a >= b}


def _subst(t, names):
    """t with each name in names replaced (by a name or a number), constant conditions folded."""
    k = t["t"]
    if k == "name":
        return names.get(t["id"], t)
    if k == "num":
        return t
    if k == "bin":
        return {**t, "left": _subst(t["left"], names), "right": _subst(t["right"], names)}
    if k == "call":
        return {**t, "args": [_subst(a, names) for a in t["args"]]}
    if k == "unary":
        x = _subst(t["operand"], names)
        if t["op"] == "Not" and x["t"] == "num":
            return _num(0 if x["value"] else 1)
        return {**t, "operand": x}
    if k == "cmp":
        left, comps = _subst(t["left"], names), [_subst(c, names) for c in t["comparators"]]
        if len(comps) == 1 and left["t"] == "num" and comps[0]["t"] == "num" and t["ops"][0] in _CMP_FN:
            return _num(1 if _CMP_FN[t["ops"][0]](left["value"], comps[0]["value"]) else 0)
        return {**t, "left": left, "comparators": comps}
    if k == "boolop":
        is_and, kept = t["op"] == "And", []
        for v in (_subst(v, names) for v in t["values"]):
            if v["t"] != "num":
                kept.append(v)
            elif bool(v["value"]) != is_and:           # a false operand of and, a true one of or
                return _num(0 if is_and else 1)
        if not kept:
            return _num(1 if is_and else 0)
        return kept[0] if len(kept) == 1 else {**t, "values": kept}
    if k == "ifexp":
        test = _subst(t["test"], names)
        if test["t"] == "num":
            return _subst(t["body"] if test["value"] else t["orelse"], names)
        return {**t, "test": test, "body": _subst(t["body"], names), "orelse": _subst(t["orelse"], names)}
    raise ValueError(k)


_BIN_TEXT = {"Add": ("+", 5), "Sub": ("-", 5), "Mult": ("*", 6), "Div": ("/", 6), "FloorDiv": ("//", 6),
             "Mod": ("%", 6), "Pow": ("**", 8)}
_CMP_TEXT = {"Eq": "==", "NotEq": "!=", "Lt": "<", "LtE": "<=", "Gt": ">", "GtE": ">=", "In": "in",
             "NotIn": "not in", "Is": "is", "IsNot": "is not"}


def unparse_formula(t, min_prec=0):
    """t as Python source, bracketed only where precedence needs it."""
    k = t["t"]
    if k == "num":
        text, prec = (str(t["value"]) if t["int"] else repr(float(t["value"]))), 9
    elif k == "name":
        text, prec = t["id"], 9
    elif k == "call":
        text, prec = f"{unparse_formula(t['func'], 9)}({', '.join(unparse_formula(a) for a in t['args'])})", 9
    elif k == "bin":
        op, prec = _BIN_TEXT[t["op"]]
        lp, rp = (9, 7) if t["op"] == "Pow" else (prec, prec + 1)
        text = f"{unparse_formula(t['left'], lp)} {op} {unparse_formula(t['right'], rp)}"
    elif k == "unary":
        if t["op"] == "Not":
            text, prec = f"not {unparse_formula(t['operand'], 3)}", 3
        else:
            text, prec = f"{'-' if t['op'] == 'USub' else '+'}{unparse_formula(t['operand'], 7)}", 7
    elif k == "cmp":
        parts = [unparse_formula(t["left"], 5)] + [f"{_CMP_TEXT[o]} {unparse_formula(c, 5)}" for o, c in zip(t["ops"], t["comparators"])]
        text, prec = " ".join(parts), 4
    elif k == "boolop":
        prec = 2 if t["op"] == "And" else 1
        text = f" {t['op'].lower()} ".join(unparse_formula(v, prec + 1) for v in t["values"])
    else:   # ifexp
        text, prec = f"{unparse_formula(t['body'], 1)} if {unparse_formula(t['test'], 1)} else {unparse_formula(t['orelse'], 0)}", 0
    return f"({text})" if prec < min_prec else text


def formula_names(t, out):
    if t["t"] == "name":
        out.add(t["id"])
    for key in ("left", "right", "operand", "test", "body", "orelse"):
        if key in t:
            formula_names(t[key], out)
    for key in ("args", "comparators", "values"):
        for c in t.get(key, ()):
            formula_names(c, out)
    return out


def _canonical(t):
    """t as text with the operands of every + and * chain in sorted order, so a reordered sum or
    product (dim0 * dim1 * dtype_size, dim1 * dim0 * dtype_size) reads the same."""
    if t["t"] == "bin" and t["op"] in ("Add", "Mult"):
        def operands(n):
            if n["t"] == "bin" and n["op"] == t["op"]:
                return operands(n["left"]) + operands(n["right"])
            return [_canonical(n)]
        return "(" + f" {_BIN_TEXT[t['op']][0]} ".join(sorted(operands(t))) + ")"
    if t["t"] in ("num", "name"):
        return unparse_formula(t)
    parts = {k: _canonical(t[k]) for k in ("left", "right", "operand", "test", "body", "orelse") if k in t}
    lists = {k: [_canonical(c) for c in t[k]] for k in ("args", "comparators", "values") if k in t}
    return f"{t['t']}:{t.get('op', '')}:{t.get('ops', '')}:{unparse_formula(t['func']) if 'func' in t else ''}:{parts}:{lists}"


def _same_formula(a, b):
    """Whether one text serves for both trees: the same once + and * operands are sorted."""
    return _canonical(a) == _canonical(b)


def per_layout(formula, layouts, names_by_layout, exact=False):
    """formula rewritten for each layout (names_by_layout[layout]: name -> replacement name), as
    one text when it is the same in every layout. Else a name whose replacement differs becomes
    "(dim0 if is_interleaved else dim1)" in place, or, for a formula that already tests
    is_interleaved, the whole is split: "<interleaved> if is_interleaved else <planar>". exact: one
    text only when the texts match, not just the values (a state's factor order is its shape)."""
    if not isinstance(formula, str):
        return formula
    try:
        tree = _tree(ast.parse(formula, mode="eval"))
    except (SyntaxError, ValueError):
        return formula
    trees = {}
    for layout in layouts:
        names = {n: {"t": "name", "id": d} for n, d in names_by_layout[layout].items()}
        names["is_interleaved"] = _num(1 if layout == "interleaved" else 0)
        trees[layout] = _subst(tree, names)
    first = trees[layouts[0]]
    same = (lambda t: unparse_formula(t) == unparse_formula(first)) if exact else (lambda t: _same_formula(first, t))
    if all(same(t) for t in trees.values()):
        return unparse_formula(first)
    if "is_interleaved" not in formula_names(tree, set()):
        inline = {}
        for n in names_by_layout["interleaved"]:
            il, pl = names_by_layout["interleaved"][n], names_by_layout["planar"][n]
            inline[n] = {"t": "name", "id": il} if il == pl else {
                "t": "ifexp", "test": {"t": "name", "id": "is_interleaved"},
                "body": {"t": "name", "id": il}, "orelse": {"t": "name", "id": pl}}
        return unparse_formula(_subst(tree, inline))
    return unparse_formula({"t": "ifexp", "test": {"t": "name", "id": "is_interleaved"},
                     "body": trees["interleaved"], "orelse": trees["planar"]})


_LITERAL_AXIS = re.compile(r"^[1-9][0-9]*$")


def is_literal_axis(v):
    """Whether an axis is a fixed literal written into shape_spec ("1": a mono input's channel axis)."""
    return isinstance(v, str) and _LITERAL_AXIS.match(v) is not None


def _is_axis_formula(v):
    """Whether an input axis is computed: a formula, not a name, a number, a literal, 'same' or 'sum'."""
    return isinstance(v, str) and not IDENTIFIER.match(v) and v not in ("same", "sum") and not is_literal_axis(v)


def _solved_axes(op):
    """(name, formula) of each computed axis of input 1: a formula with one name nothing else defines,
    which tisp solves from the input's actual extent (ifftr1dBatched's fft_size, from its spectrum
    width "2 * fft_size if in_mode == 1 else fft_size + 2"). The name is then an output axis."""
    if not op.inputs or op.inputs[0].variadic:
        return []
    port = op.inputs[0]
    known = _computed_axis_names(op, port)
    solved = []
    for v in (port.channels, port.block_size):
        if not _is_axis_formula(v):
            continue
        try:
            tree = ast.parse(str(v), mode="eval")
        except SyntaxError:
            continue
        free = sorted({n.id for n in ast.walk(tree) if isinstance(n, ast.Name)} - known - set(FORMULA_FUNCS))
        if len(free) == 1:
            solved.append((free[0], v))
    return solved


def _computed_axis_names(op, port):
    """The names a computed input axis may use besides the one it solves for: config parameters,
    the stream counts and the port's other axis when it is a name (tisp's type relation knows these)."""
    names = {q.name for q in op.build_time_params if not q.array} | _count_names(op)
    names |= {v for v in (port.channels, port.block_size) if isinstance(v, str) and IDENTIFIER.match(v)}
    return names


def same_as_input_index(port, num_inputs=1) -> Optional[int]:
    """Returns 0-based input index if port.same_as_input refers to an input, else None."""
    val = getattr(port, "same_as_input", False) if not isinstance(port, dict) else port.get("same_as_input", False)
    if val is False or val is None:
        return None
    if val is True:
        return 0
    if isinstance(val, int):
        return val - 1 if val > 0 else 0
    if isinstance(val, str):
        v = val.strip().lower()
        if v in ("true", "yes"):
            return 0
        if v in ("false", "no", "none", ""):
            return None
        m = re.match(r"(?:input\s*)?(\d+)", v)
        if m:
            idx = int(m.group(1)) - 1
            return max(0, idx)
    return None


def output_only_axes(op, index=0):
    """(channels, samples) of output index+1 (default output 1) that are names no input has
    (router's num_out_channels), else None: they become out_dim0/out_dim1, that output's. A variadic
    output's axes are per stream and have no single dim."""
    if len(op.outputs) <= index or op.outputs[index].variadic or same_as_input_index(op.outputs[index]) is not None:
        return None, None
    in_axes = set(op.inputs[0].axis_names()) if op.inputs else set()
    port = op.outputs[index]
    return tuple(v if isinstance(v, str) and IDENTIFIER.match(v) and v not in ("same", "sum") and v not in in_axes
                 else None for v in (port.channels, port.block_size))


_OUT_SAME_SOURCE = re.compile(r"same:(\d+)\Z")


def _fixed_out_is_template_type(op, port):
    """A fixed output written as T: the template input supports exactly one data type and it is the output's (the SDK
    convention for float-only nodes, Whitenoise<T>). Otherwise a fixed output is the concrete C++ type."""
    if not op.inputs:
        return False
    dts = set(op.inputs[dtype_plan(op)["primary"]].dtypes)
    return len(dts) == 1 and port.dtype_fixed in dts


def out_dtype_plan(op):
    """How each output gets its C++ type: {"kinds": [(kind, j)], "templates": [k, ...], "explicit": bool}. kind is
    "input" (follows input0's type T), "template" (an output of its own template parameter), "same" (shares template
    output j's parameter), "fixed" (one data type, not a template parameter) or "bad" (dtype_source is not one of
    those; j is the text).
    The rule, derived from each output's relation (an explicit dtype_source overrides it per output):
      - same as an input: that input's T / T<k>;
      - fixed: always the plain C++ type (a source's too), never a template parameter (except T itself when the one
        template input type is the output's, Whitenoise<T>);
      - parameter / map: its own template parameter, the first TOut, then TOut1, TOut2, ... each with its own data types.
    Outputs share one template only through an explicit dtype_source "same:j"."""
    explicit = any(p.dtype_source is not None for p in op.outputs)
    kinds = []
    for port in op.outputs:
        s = port.dtype_source
        if s is None:
            if port.dtype_relation == "same":
                kinds.append(("input", None))
            elif port.dtype_relation == "fixed":
                kinds.append(("input", None) if _fixed_out_is_template_type(op, port) else ("fixed", None))
            else:
                kinds.append(("template", None))
            continue
        m = _OUT_SAME_SOURCE.match(s) if isinstance(s, str) else None
        kinds.append(("template", None) if s == "template" else ("fixed", None) if s == "fixed"
                     else ("same", int(m.group(1))) if m else ("bad", s))
        if kinds[-1][0] == "fixed" and _fixed_out_is_template_type(op, port):
            kinds[-1] = ("input", None)
    templates = [k for k, kd in enumerate(kinds) if kd[0] == "template"]
    # every output's type is named by its own kind when explicit, or a fixed output or several template outputs exist
    typed = explicit or len(templates) > 1 or any(p.dtype_relation == "fixed" for p in op.outputs)
    return {"kinds": kinds, "explicit": explicit, "typed_by_kind": typed, "templates": templates}


def template_output_only(op):
    """Whether the node's template type T comes from its outputs alone: derived (a source, no inputs, with a
    template output); the spec's template_output_only flag is still honored when set (even with inputs)."""
    return bool(op.template_output_only) or (not op.inputs and bool(out_dtype_plan(op)["templates"]))


def out_typed_by_kind(op):
    """Whether each output's C++ type is named by its own kind (explicit dtype_source, a fixed output, or several
    template outputs): the kernel spec then types every output and sizes it by its own type."""
    return out_dtype_plan(op)["typed_by_kind"]


def out_dtype_ports(op):
    """The outputs whose data type is a parameter of its own dropdown: every template output of that kind."""
    plan = out_dtype_plan(op)
    return [op.outputs[k] for k in plan["templates"] if op.outputs[k].dtype_relation == "parameter"]


def _out_dtype_port(op):
    """The output whose data type is a parameter (dtype_relation "parameter"), or None."""
    ports = out_dtype_ports(op)
    return ports[0] if ports else None


def out_typed_port(op):
    """The first output whose data type is not input0's (parameter, fixed or map): the node's TOut."""
    templates = out_dtype_plan(op)["templates"]
    return op.outputs[templates[0]] if templates else None


def out_extra_templates(op):
    """The templated outputs after the first, as (output index, port): the node's TOut<k>."""
    plan = out_dtype_plan(op)
    return [(k, op.outputs[k]) for k in plan["templates"][1:]]


def valid_dtype_input(op, port):
    """The output's dtype_input names an existing input other than the template input (it is written as the
    relation's index)."""
    k = port.dtype_input
    return (isinstance(k, int) and not isinstance(k, bool) and 0 <= k < len(op.inputs)
            and k != dtype_plan(op)["primary"])


def _out_type_name(op, k):
    """Output k's C++ type in the node: T (follows input0), TOut (the first template output's and its sharers'),
    TOut<j> (another template output j's and its sharers'), or None for a fixed output (see _out_fixed_dtype)."""
    plan = out_dtype_plan(op)
    kind, j = plan["kinds"][k]
    root = k if kind == "template" else j if kind == "same" and isinstance(j, int) else None
    if kind == "input":
        k_in = op.outputs[k].dtype_input
        return input_type_name(op, k_in) if valid_dtype_input(op, op.outputs[k]) else "T"
    if kind == "fixed" or root is None or root >= len(op.outputs):
        return None
    return "TOut" if root == plan["templates"][0] else f"TOut{root}"


def out_sizeof_type(op, k):
    """The C++ type whose sizeof is output k's element size (explicit form): T, TOut, TOut<j>, or a fixed type's."""
    fixed = out_fixed_dtype(op, k)
    return DTYPE_TABLES.cpp_type(fixed) if fixed else _out_type_name(op, k)


def out_fixed_dtype(op, k):
    """Output k's one data type when it is a fixed output (dtype_source "fixed"), else None."""
    kind, _ = out_dtype_plan(op)["kinds"][k]
    if kind == "input" and valid_dtype_input(op, op.outputs[k]) \
            and dtype_plan(op)["kinds"][op.outputs[k].dtype_input][0] == "fixed":
        return fixed_port_dtype(op, op.inputs[op.outputs[k].dtype_input])    # typed by a fixed input
    return op.outputs[k].dtype_fixed if kind == "fixed" else None


def out_dtype_pairs(op, port):
    """(input dtype, output dtype) pairs the node is built for when the port limits them (a map, or a
    parameter with dtype_allowed), else None (every input dtype with every output dtype)."""
    if port.dtype_relation == "map":
        return [(i, o) for i, o in (port.dtype_map or {}).items()]
    if port.dtype_relation == "parameter" and port.dtype_allowed:
        return [(i, o) for i, outs in port.dtype_allowed.items() for o in outs]
    return None


def out_dtype_types(op, port):
    """The output dtypes (the node's TOut instantiations) of a non-input0 output."""
    if port.dtype_relation == "fixed":
        return [port.dtype_fixed]
    pairs = out_dtype_pairs(op, port)
    if pairs is not None:
        return list(dict.fromkeys(o for _, o in pairs))
    return _out_dtype_choices(port)


def _out_dtype_choices(port):
    return list(PORT_DTYPES if port.dtype_choices is None else port.dtype_choices)


def out_dtype_labels(port):
    """The dropdown's enum, data type -> label (the data type itself unless labelled)."""
    labelled = port.dtype_choices if isinstance(port.dtype_choices, dict) else {}
    return {dt: str(labelled.get(dt, dt)).strip() for dt in _out_dtype_choices(port)}


def out_dtype_default(port):
    return port.dtype_default or next(iter(_out_dtype_choices(port)), "float32")


def axes_to_dims(op, in_index=0, out_index=0):
    """Rewrites a formula over axis names into positions, per supported layout: input in_index+1's
    axes (default input 1's) into dim0/dim1, an axis only output out_index+1 has into
    out_dim0/out_dim1. The master JSON holds positions only; a port's own memory policy
    (memory.input / memory.output entry k) reads its own port's as dim0/dim1, out_dim0/out_dim1."""
    channels, samples = op.inputs[in_index].axis_names() if in_index < len(op.inputs) else DEFAULT_AXES
    out_channels, out_samples = output_only_axes(op, out_index)
    layouts = [l for l in LAYOUTS if l in op.supported_layouts]
    by_layout = {"interleaved": {samples: "dim0", channels: "dim1"},
                 "planar": {channels: "dim0", samples: "dim1"}}
    for name, il, pl in ((out_samples, "out_dim0", "out_dim1"), (out_channels, "out_dim1", "out_dim0")):
        if name and name not in by_layout["planar"]:
            by_layout["interleaved"][name], by_layout["planar"][name] = il, pl
    return lambda formula, exact=False: per_layout(formula, layouts, by_layout, exact)


def _is_string_type(ptype):
    """Whether ptype is the text type: "string", or its C++ spelling "const char*" / "const char *"."""
    return isinstance(ptype, str) and re.sub(r"\s+", "", ptype) in ("string", "constchar*")


def is_number(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def is_whole(v):
    return isinstance(v, int) and not isinstance(v, bool)


def _element_check(ptype):
    """(check, description) for one value of a parameter type."""
    if ptype in INTEGER_RANGES:
        lo, hi = INTEGER_RANGES[ptype]
        return (lambda v: is_whole(v) and lo <= v <= hi,
                f"a whole number ({ptype} range)" if lo < 0 else f"a whole number from 0 to {hi}")
    if is_template_type(ptype):
        return is_number, "a number"
    return {
        STRING_TYPE: (lambda v: isinstance(v, str), "text"),
        "float": (lambda v: is_number(v) and abs(v) < FLT_MAX + FLT_HALF_ULP,
                  "a number within the float range (-3.4028235e+38 to 3.4028235e+38)"),
        "double": (is_number, "a number"),
        "bool": (lambda v: isinstance(v, bool) or v in (0, 1), "true/false (or 0/1)"),
    }[ptype]


def _leaves(v):
    """The elements of a default, a nested list (a 2-D array's rows) read row by row."""
    if not isinstance(v, list):
        return [v]
    return [x for e in v for x in _leaves(e)]


def bypass_param(description=""):
    """The bypass parameter, as every SDK audio node declares it (gain_nch, fir, limiter, ...); description
    replaces the standard text."""
    return Parameter(name=BYPASS_PARAM, display_name="Bypass Mode", type="uint32_t", value=0, gui_widget="dropdown",
                     tooltip=(description or "").strip() or "Bypass mode: 0 applies processing, 1 copies input to output.",
                     choices={"0": "Normal", "1": "Bypass"})


def _runtime_with_bypass(op):
    """The runtime parameters with bypassMode first when op.bypass."""
    return ([bypass_param(op.bypass_description)] if op.bypass else []) + list(op.runtime_params)


def _one_line(text):
    return isinstance(text, str) and "\n" not in text and "\r" not in text


def param_description(p):
    return p.tooltip.strip() or p.name


LAYOUT_PARAM = "is_interleaved"
LAYOUT_LABELS = {"0": "Planar", "1": "Interleaved"}


def layout_required(op):
    """Whether the node takes is_interleaved: it supports both layouts and its signal shapes depend on the
    layout (a per-layout shape, or a layout-free dims port whose axes read is_interleaved)."""
    if op.layout_param is False or not {"interleaved", "planar"} <= set(op.supported_layouts):
        return False        # False: an imported layout-free descriptor (dims shapes) that declares no is_interleaved
    ports = list(op.inputs) + list(op.outputs)
    return any(not getattr(port, "dims", False) or LAYOUT_PARAM in f"{port.channels} {port.block_size}"
               for port in ports)


def _check_trigger_values(q, values, where, err, at, label, seen_values=None):
    """Report each of `values` that does not suit parameter q (type, choices, range); a repeated one when
    seen_values (a list) is given."""
    for v in values:
        if isinstance(v, bool) or not isinstance(v, (int, str)) or (isinstance(v, str) and not v.strip()):
            err(f"{where}: {label} value {v!r} must be a whole number or text", at)
            continue
        if seen_values is not None:
            if str(v) in seen_values:
                err(f"{where}: {label} value {v!r} is given twice", at)
            seen_values.append(str(v))
        if q.choices:
            if str(v) not in {str(k) for k in q.choices}:
                err(f"{where}: {label} value {v!r} is not one of its choices "
                    f"({', '.join(str(k) for k in q.choices)})", at)
            continue
        if q.type == "bool":
            if str(v) not in ("0", "1", "true", "false"):
                err(f"{where}: {label} value {v!r} must be 0 or 1", at)
            continue
        try:
            num = float(v)
        except ValueError:
            err(f"{where}: {label} value {v!r} must be a number for {q.type}", at)
            continue
        if q.type != "float" and q.type != "double" and not num.is_integer():
            err(f"{where}: {label} value {v!r} must be a whole number for {q.type}", at)
        elif q.type in INTEGER_RANGES and not INTEGER_RANGES[q.type][0] <= num <= INTEGER_RANGES[q.type][1]:
            err(f"{where}: {label} value {v!r} is outside {q.type}", at)
        elif (q.min is not None and num < q.min) or (q.max is not None and num > q.max):
            err(f"{where}: {label} value {v!r} is outside its range {q.min} to {q.max}", at)


def _check_conditional_disable(op, p, where, err, row):
    """Report what is wrong with p.conditional_disable (a Config or Runtime scalar): the trigger value(s) must
    suit p's type, choices and range; disable_params must be other, existing, non-duplicate parameters."""
    cd = p.conditional_disable
    if cd in (None, {}, []):
        return
    at = f"{row}.conditional_disable"
    if p.array:
        err(f"{where}: a conditional disable applies to a scalar parameter", at)
        return
    entries = cd if isinstance(cd, list) else [cd]
    names = {q.name for q in list(op.build_time_params) + list(op.runtime_params)} - {p.name}
    seen_values = []
    for e in entries:
        if not (isinstance(e, dict) and set(e) == {"when_value", "disable_params"}):
            err(f"{where}: a conditional disable is {{when_value, disable_params}}", at)
            continue
        values = e["when_value"] if isinstance(e["when_value"], list) else [e["when_value"]]
        if not values:
            err(f"{where}: conditional disable needs a value to trigger on", at)
        _check_trigger_values(p, values, where, err, at, "conditional disable", seen_values)
        targets = e["disable_params"]
        if not isinstance(targets, list) or not targets or not all(isinstance(t, str) for t in targets):
            err(f"{where}: conditional disable needs a list of parameters to disable", at)
            continue
        if p.name in targets:
            err(f"{where}: it cannot disable itself", at)
        if len(set(targets)) != len(targets):
            err(f"{where}: conditional disable lists a parameter twice", at)
        for t in dict.fromkeys(targets):
            if t != p.name and t not in names:
                err(f"{where}: conditional disable names '{t}', which is not a parameter of this operator", at)


def node_build_params(op):
    """The config parameters in the node's Config: all but a variadic side's stream count,
    which the node reads from its buffer list (numBufs)."""
    var_in, var_out = variadic_sides(op)
    in_count = variadic_count_name(op, "inputs")
    out_count = variadic_count_name(op, "outputs")
    return [p for p in op.build_time_params
            if not p.shape_only and not ((var_in and (p.name == in_count or getattr(p, "is_variadic_count", None) == "inputs")) or
                    (var_out and (p.name == out_count or getattr(p, "is_variadic_count", None) == "outputs")))]


def existing_descriptors():
    out = []
    for path in operator_files():
        try:
            out.append(json.loads(path.read_text()))
        except (OSError, json.JSONDecodeError):
            continue
    return out


def _port_keyed(spec):
    """Whether a parameter's dtype map is keyed by a port's dtype (specifier input_dtype / output_dtype)."""
    return isinstance(spec, dict) and spec.get("mode") == "map" and spec.get("specifier") in ("input_dtype", "output_dtype")


def _check_param_dtype_maps(op, err):
    """Report a templated scalar dtype (Param.dtype_map_spec) the descriptor would reject, through the one
    validator the loader uses (tisp.common.descriptor_dtype.validate_param_dtype_maps). One parameter at a
    time: the others stand in as fixed (or a valid mapped) dtype, so each error names its own parameter."""
    lists = (("build_time_params", op.build_time_params, op.build_fields),
             ("runtime_params", op.runtime_params, range(len(op.runtime_params))))
    scalars = [(lst, k, p) for lst, params, fields in lists for p, k in zip(params, fields) if not p.array]
    arrays = [(lst, k, p) for lst, params, fields in lists for p, k in zip(params, fields)
              if p.array and p.dtype_map_spec is not None]
    for lst, k, p in (*arrays, *((l, k, p) for l, k, p in scalars if p.dtype_map_spec is not None)):
        if _port_keyed(p.dtype_map_spec):
            err(f"Parameter '{p.name}': a dtype map keyed by a port's dtype is not supported; set the Data Type to "
                "Same as Input k (T<k>) / Same as Output k (TOut<k>), or key the map by another parameter's value",
                f"{lst}.{k}.dtype_map_spec")
    arrays = [a for a in arrays if not _port_keyed(a[2].dtype_map_spec)]
    for lst, k, p in arrays:
        try:
            DTYPE_TABLES.validate_embedded_dtype_maps({"name": op.name, "parameters": {
                "construction_constants": [{"parameter_name": q.name, "dtype": PARAM_TYPES.get(q.type, "float32")}
                                           for _, _, q in scalars],
                "embedded_params": [{"parameter_name": p.name, "dtype": p.dtype_map_spec}]}})
        except ValueError as e:
            err(str(e), f"{lst}.{k}.dtype_map_spec")
    if not any(p.dtype_map_spec is not None for _, _, p in scalars):
        return
    dummy = {"mode": "map", "specifier": "input_dtype", "dtype_map": {"float32": "float32"}}

    def entry(p, own):
        if p.dtype_map_spec is None:
            return {"parameter_name": p.name, "dtype": PARAM_TYPES.get(p.type, "float32")}
        return {"parameter_name": p.name, "dtype": p.dtype_map_spec if own else dummy}

    for lst, k, p in scalars:
        if p.dtype_map_spec is None or _port_keyed(p.dtype_map_spec):
            continue
        if not isinstance(p.dtype_map_spec, dict):
            err(f"Parameter '{p.name}': dtype_map_spec must be an object", f"{lst}.{k}.dtype_map_spec")
            continue
        desc = {"name": op.name, "parameters": {"construction_constants": [entry(q, q is p) for _, _, q in scalars]},
                "signal_inputs": [{"index": i, "shape_spec": {"is_variadic": port.variadic}}
                                  for i, port in enumerate(op.inputs)],
                "signal_outputs": [{"index": i, "dtype": out_dtype_of(op, port), "shape_spec": {"is_variadic": port.variadic}}
                                   for i, port in enumerate(op.outputs)]}
        try:
            DTYPE_TABLES.validate_param_dtype_maps(desc)
        except ValueError as e:
            err(str(e), f"{lst}.{k}.dtype_map_spec")
            continue
        for key, v in (p.dtype_map_spec.get("dtype_map") or {}).items():
            if v not in SCALAR_DTYPE_NAMES:
                err(f"Parameter '{p.name}': dtype_map[{key!r}] = {v!r} is not a scalar parameter dtype "
                    f"({', '.join(SCALAR_DTYPE_NAMES)})",
                    f"{lst}.{k}.dtype_map_spec")


def check(op: CustomOperator) -> List[str]:
    """Return every problem with the intake fields (empty when they are valid)."""
    return [msg for msg, _ in check_problems(op)]


def check_problems(op: CustomOperator) -> List[tuple]:
    """Every problem with the intake fields as (message, field): field is the Operator Spec path the problem is
    about ("inputs.0.channels", "runtime_params.2.value"), a row ("states.1"), or None for the whole operator."""
    problems = []
    at = [None]         # the row the next problems are about, unless one names its own field

    def err(msg, field=None):
        problems.append((msg, field if field is not None else at[0]))

    def param_field(name, key=None):
        """The Operator Spec path of the parameter called name (or of its key), None when there is none."""
        for lst, params, fields in (("build_time_params", op.build_time_params, op.build_fields),
                                    ("runtime_params", op.runtime_params, range(len(op.runtime_params))),
                                    ("build_time_params", op.codegen_values, op.codegen_fields)):
            for p, k in zip(params, fields):
                if p.name == name:
                    return f"{lst}.{k}" + (f".{key}" if key else "")
        return None

    if op.library not in LIBRARIES:
        err(f"SDK library must be one of {', '.join(LIBRARIES)}", "library")
    group = op.gui.group
    # Any library may name a new group; a library that fixes the group (LIBRARY_GUI_GROUPS: custom) requires it
    if not isinstance(group, str) or not group.strip() or group != group.strip() or len(group) > GUI_GROUP_MAX \
            or not group.isprintable():
        err(f"Category must be one of {', '.join(GUI_GROUPS)}, or a new group name "
            f"(1 to {GUI_GROUP_MAX} characters, no leading or trailing spaces)", "gui.group")
    elif op.library in LIBRARY_GUI_GROUPS and group != LIBRARY_GUI_GROUPS[op.library]:
        err(f"Category must be '{LIBRARY_GUI_GROUPS[op.library]}' for a {op.library} library operator", "gui.group")
    if op.gui.shape_widget and op.gui.shape_widget not in NODE_SHAPES:
        err(f"GUI shape '{op.gui.shape_widget}' must be one of {', '.join(NODE_SHAPES)} (or blank: from the ports)",
            "gui.shape_widget")
    if op.gui.icon_widget and op.gui.icon_widget.strip() not in NODE_ICONS and not any(op.gui.icon_widget.strip().lower().endswith(ext) for ext in ('.png', '.svg', '.jpg', '.jpeg', '.bmp')) and '/' not in op.gui.icon_widget and '\\' not in op.gui.icon_widget:
        err(f"GUI icon '{op.gui.icon_widget}' must be one of {', '.join(NODE_ICONS)} or an image file path (or blank)",
            "gui.icon_widget")

    if not isinstance(op.name, str) or not IDENTIFIER.match(op.name):
        err("Name must start with a letter or '_' and contain only letters, digits and '_'", "name")
    if op.display_name and not _one_line(op.display_name):
        err("Operator display name must be one line of text", "display_name")
    if not isinstance(op.id, int) or isinstance(op.id, bool) or op.id <= 0 or op.id % 100:
        err("ID must be a positive multiple of 100", "id")
    for desc in existing_descriptors():
        if desc.get("name") == op.name and desc.get("master_id") == op.id:
            continue    # this operator, installed before: generating again replaces it (with force)
        if desc.get("name") == op.name:
            err(f"Name '{op.name}' is already used by an operator in jsons/", "name")
        if desc.get("master_id") == op.id:
            err(f"ID {op.id} is already used by operator '{desc.get('name')}'", "id")

    layouts = list(op.supported_layouts or [])
    if not layouts or any(l not in LAYOUTS for l in layouts) or len(set(layouts)) != len(layouts):
        err("Supported data format must be interleaved, planar, or both", "supported_layouts")
    elif op.default_layout is not None and op.default_layout not in layouts:
        err(f"Default data format '{op.default_layout}' is not one of the supported formats", "default_layout")
    bad_devices = [d for d in op.supported_devices if d not in DEVICES]
    if bad_devices:
        err(f"Unknown device(s) {', '.join(bad_devices)}; supported: {', '.join(DEVICES)}", "supported_devices")

    seen = {}

    def claim(name, what, field=None):
        if not isinstance(name, str) or not IDENTIFIER.match(name):
            err(f"{what} name '{name}' is not a valid identifier", field)
        elif name in seen:
            err(f"{what} name '{name}' is already used by {seen[name]}", field)
        else:
            seen[name] = what

    build_names = {p.name for p in op.build_time_params if isinstance(p.name, str)}
    axis_names = set(op.inputs[0].axis_names()) if op.inputs else set(DEFAULT_AXES)
    var_in, var_out = variadic_sides(op)
    in_count = variadic_count_name(op, "inputs")
    out_count = variadic_count_name(op, "outputs")
    if var_in or var_out:
        if var_in:
            claim(in_count, "Variadic input count", "inputs.0.count_param")
        if var_out:
            claim(out_count, "Variadic output count", "outputs.0.count_param")
            if op.outputs[0].split_axis in VARIADIC_LISTS:
                claim(VARIADIC_LISTS[op.outputs[0].split_axis], "Variadic output stream list", "outputs.0.split_axis")

    if op.template_output_only and out_typed_port(op) is None:
        err("The template type from the output alone needs an output data type that follows a parameter",
            "template_output_only")
    both_layouts = {"interleaved", "planar"} <= set(op.supported_layouts)
    if op.layout_param is False:
        pass
    elif op.layout_param is not None and not both_layouts:
        err(f"{op.name}: supports one layout, so it takes no {LAYOUT_PARAM} parameter", "layout_param")
    if op.layout_param is None and layout_required(op):
        claim(LAYOUT_PARAM, "Interleaved layout parameter", "layout_param")    # emitted automatically
    if op.layout_param is not None and op.layout_param is not False:
        lp = op.layout_param
        if not isinstance(lp, dict):
            err("Interleaved layout parameter: expected an object", "layout_param")
        else:
            claim(LAYOUT_PARAM, "Interleaved layout parameter", "layout_param")
            unknown = sorted(set(lp) - {"default", "tooltip", "enum"})
            if unknown:
                err(f"Interleaved layout parameter: unknown field(s) {', '.join(unknown)}", "layout_param")
            if "enum" in lp and lp["enum"] != LAYOUT_LABELS:
                err(f"{op.name}: {LAYOUT_PARAM} enum {json.dumps(lp['enum'], separators=(',', ':'))} must be exactly "
                    f"{json.dumps(LAYOUT_LABELS, separators=(',', ':'))}: 0 = Planar, 1 = Interleaved", "layout_param.enum")
            if lp.get("default", 1) not in (0, 1) or isinstance(lp.get("default", 1), bool):
                err("Interleaved layout parameter: the default is 0 (planar) or 1 (interleaved)", "layout_param.default")
            for key in ("tooltip",):
                if key in lp and not (isinstance(lp[key], str) and _one_line(lp[key])):
                    err(f"Interleaved layout parameter: {key} must be one line of text", f"layout_param.{key}")

    def check_dtypes(dtypes, where, field):
        if not dtypes:
            err(f"{where}: select at least one data type", field)
        for dt in dtypes:
            if dt not in PORT_DTYPES:
                err(f"{where}: data type '{dt}' must be one of {', '.join(PORT_DTYPES)}", field)

    if any(p.variadic for p in op.inputs) and len(op.inputs) > 1:
        err(f"A variadic input must be the only input: it already takes {MIN_STREAMS} to "
            f"{MAX_STREAMS} streams", "inputs")
    if any(p.variadic for p in op.outputs) and len(op.outputs) > 1:
        err(f"A variadic output must be the only output: it already gives {MIN_STREAMS} to "
            f"{MAX_STREAMS} streams", "outputs")
    if len(op.outputs) > MAX_STREAMS:
        err(f"An operator has at most {MAX_STREAMS} outputs", "outputs")
    if var_in and var_out:
        err("Only one side can be variadic: an input that takes several streams, or an "
            "output that gives several", "outputs.0")
    tmpl = op.template_input
    if op.inputs and (isinstance(tmpl, bool) or not isinstance(tmpl, int) or not 0 <= tmpl < len(op.inputs)):
        err(f"template_input must be the index (0 to {max(len(op.inputs) - 1, 0)}) of an input", "template_input")
    elif op.inputs and op.inputs[tmpl].variadic and tmpl:
        err("A variadic input cannot supply the template type", "template_input")
    plan = dtype_plan(op) if op.inputs else None
    if plan and len(plan["templates"]) > 1 and op.template_output_only:
        err("The template type from the output alone cannot be combined with several template inputs",
            "template_output_only")
    for i, port in enumerate(op.inputs):
        where = f"Input {i + 1}"
        at[0] = f"inputs.{i}"
        claim(port.name, where, f"inputs.{i}.name")
        check_dtypes(port.dtypes, where, f"inputs.{i}.dtypes")
        kind, j = plan["kinds"][i]
        src_field = f"inputs.{i}.dtype_source"
        if kind == "bad":
            err(f"{where}: dtype_source '{j}' must be template, fixed or same:<input index>", src_field)
        elif kind == "same":
            if not 0 <= j < len(op.inputs) or j == i or plan["kinds"][j][0] != "template":
                err(f"{where}: 'Same as Input {j + 1}' needs Input {j + 1} to be a template parameter input", src_field)
            elif set(port.dtypes) != set(op.inputs[j].dtypes):
                err(f"{where}: 'Same as Input {j + 1}' needs the same data types as Input {j + 1} "
                    f"({', '.join(op.inputs[j].dtypes)})", src_field)
        elif kind == "fixed" and len(set(port.dtypes)) != 1:
            if port.dtype_source is None:
                # The C++ template type comes from the template input (codegen.template_from = signal_inputs[k].dtype):
                # every other input either shares its data types or is one fixed type (an int32 index input of a float op)
                p0 = plan["primary"]
                err(f"{where}: select Input {p0 + 1}'s data types or exactly one fixed data type (the C++ template "
                    f"type comes from Input {p0 + 1}: codegen.template_from = signal_inputs[{p0}].dtype)", src_field)
            else:
                err(f"{where}: a fixed C++ type needs exactly one fixed data type", f"inputs.{i}.dtypes")
        names = []
        for label, value, key in (("channel axis", port.channels, "channels"), ("sample axis", port.block_size, "block_size")):
            at[0] = f"inputs.{i}.{key}"
            if is_whole(value):
                if value <= 0:
                    err(f"{where}: a fixed {label} must be a positive whole number")
            elif is_literal_axis(value) and not port.variadic:
                pass        # a literal in shape_spec ("1"): a fixed extent, no name of its own
            elif _is_axis_formula(value) and i == 0 and not port.variadic:
                # A computed axis: tisp solves its one unknown name from the input's extent
                known = _computed_axis_names(op, port)
                problem = _formula_problem(value, known | {n for n, f in _solved_axes(op) if f == value})
                if not any(f == value for _, f in _solved_axes(op)):
                    err(f"{where}: computed {label} '{value}' needs exactly one name of its own, which tisp solves "
                        f"from the input's extent (as ifftr1dBatched's fft_size); the others must be config "
                        f"parameters or the other axis")
                elif problem:
                    err(f"{where}: computed {label} '{value}' {problem}")
            elif not isinstance(value, str) or not IDENTIFIER.match(value):
                err(f"{where}: {label} '{value}' must be a name or a positive whole number"
                    f"{' (a formula only on input 1)' if _is_axis_formula(value) else ''}")
            elif value in FORMULA_NAMES or value in FORMULA_FUNCS or value == INPUT_PITCH:
                err(f"{where}: {label} name '{value}' is reserved")
            else:
                names.append(value)
        at[0] = f"inputs.{i}"
        if len(names) == 2 and names[0] == names[1]:
            err(f"{where}: the channel and sample axes need different names", f"inputs.{i}.block_size")
        if port.stream_axis is not None:
            if port.stream_axis not in STREAM_AXES:
                err(f"{where}: the axis that differs per stream must be channels or samples (or none)",
                    f"inputs.{i}.stream_axis")
            elif not port.variadic:
                err(f"{where}: an axis that differs per stream applies to a variadic input", f"inputs.{i}.stream_axis")
            elif not isinstance(getattr(port, _axis_field(port.stream_axis)), str):
                err(f"{where}: the {port.stream_axis} axis differs per stream, so it must be a name, not a number",
                    f"inputs.{i}.{_axis_field(port.stream_axis)}")
        clash = set(names) & build_names | set(names) & {p.name for p in op.runtime_params}
        for n in sorted(clash):
            err(f"{where}: axis name '{n}' is also a parameter name",
                f"inputs.{i}.{'channels' if port.channels == n else 'block_size'}")

    # A per-stream axis is a list (one extent per stream) when formulas are evaluated, so
    # it, and the dim that holds it, cannot size anything; the stream count can.
    per_stream = per_stream_names(op)
    solved = {n for n, _ in _solved_axes(op)}      # a computed input axis's own name: an output axis
    text_names = {q.name for q in op.build_time_params + op.runtime_params if q.type == STRING_TYPE}
    # the operator's shape_helpers.computed names (op_derived: each array's own axis, then the operator's own
    # formulas; the master JSON lists both under computed). TVM binds them before it resolves the output
    # shape (an own axis from its array's size), so they are usable in output shapes and size formulas alike
    shape_names = (axis_names | solved | (build_names - text_names) | _count_names(op) | set(op_derived(op))) - per_stream
    # An output axis may be any input's (a matrix product's [rows_a, cols_b] takes cols_b from input 2); one
    # output 1 has reaches size formulas as out_dim0/out_dim1, as any axis only the output has
    later_axes = {n for port in op.inputs[1:] if not port.variadic for n in port.axis_names()
                  if isinstance(n, str) and IDENTIFIER.match(n)} - axis_names
    op_axis_names = set(op_derived(op)) | set(op_allowed(op))   # the operator's shape_helpers block: names, never rewritten
    size_names = (FORMULA_NAMES | axis_names | solved | (build_names - text_names) | _count_names(op)
                  | (later_axes & set(output_only_axes(op))) | op_axis_names) - per_stream
    in_names = "/".join(sorted(axis_names - per_stream))
    out_names = shape_names | later_axes | {"is_interleaved"}     # the node's layout, 1 or 0
    out_in_names = "/".join(sorted((axis_names | later_axes) - per_stream))
    own_names = set()
    codegen_names = {cv.name for cv in op.codegen_values}
    for a, q in _own_axes(op):     # an array's own axis, from its tensor (a codegen parameter may pass it on)
        if a not in codegen_names:
            claim(a, f"An axis of '{q}'", param_field(q, "size"))
        own_names.add(a)

    at[0] = "outputs"
    for i, port in enumerate(op.outputs):
        where = f"Output {i + 1}"
        at[0] = f"outputs.{i}"
        claim(port.name, where, f"outputs.{i}.name")
        if port.dtype_input is not None:
            di = port.dtype_input
            if not isinstance(di, int) or isinstance(di, bool) or di < 0:
                err(f"{where}: the input whose data type it has must be an input number", f"outputs.{i}.dtype_input")
            elif not op.inputs:
                err(f"{where}: an operator with no inputs has no input to take a data type from", f"outputs.{i}.dtype_input")
            elif di >= len(op.inputs):
                err(f"{where}: same data type as Input {di + 1}, but the operator only has {len(op.inputs)} input(s)",
                    f"outputs.{i}.dtype_input")
            elif port.dtype_relation != "same":
                err(f"{where}: only the 'same' data type relation can follow an input", f"outputs.{i}.dtype_input")
            elif port.variadic or any(q.variadic for q in op.inputs):
                err(f"{where}: a multi-port input or output cannot follow a chosen input's data type",
                    f"outputs.{i}.dtype_input")
        if port.dtype_relation not in DTYPE_RELATIONS:
            err(f"{where}: data type relation must be one of {', '.join(DTYPE_RELATIONS)}", f"outputs.{i}.dtype_relation")
        elif port.dtype_relation == "parameter":
            if not isinstance(port.dtype_parameter, str) or not port.dtype_parameter.strip():
                err(f"{where}: name the parameter that sets the data type", f"outputs.{i}.dtype_parameter")
            elif any(port is q for q in out_dtype_ports(op)):    # each parameter-typed output has its own
                claim(port.dtype_parameter, f"{where} data type parameter", f"outputs.{i}.dtype_parameter")
            choices = _out_dtype_choices(port)
            check_dtypes(choices, f"{where} data type parameter", f"outputs.{i}.dtype_choices")
            if len(set(choices)) != len(choices):
                err(f"{where}: the data type parameter lists a data type twice", f"outputs.{i}.dtype_choices")
            if isinstance(port.dtype_choices, dict) and not all(
                    isinstance(v, str) and v.strip() for v in port.dtype_choices.values()):
                err(f"{where}: each data type choice needs a label", f"outputs.{i}.dtype_choices")
            if not _one_line(port.dtype_display_name):
                err(f"{where}: the data type parameter's name (the GUI's) must be one line of text",
                    f"outputs.{i}.dtype_display_name")
            if port.dtype_default is not None and port.dtype_default not in choices:
                err(f"{where}: the data type parameter's default '{port.dtype_default}' is not one of its "
                    f"data types ({', '.join(choices)})", f"outputs.{i}.dtype_default")
            if port.dtype_allowed is not None:
                allowed = port.dtype_allowed
                if not isinstance(allowed, dict) or not allowed or not all(
                        isinstance(v, list) and v for v in allowed.values()):
                    err(f"{where}: the allowed data types are {{input data type: [output data types]}}",
                        f"outputs.{i}.dtype_allowed")
                else:
                    in_dtypes = op.inputs[0].dtypes if op.inputs else []
                    for k, v in allowed.items():
                        if k not in in_dtypes:
                            err(f"{where}: allowed data types for '{k}', which is not an Input 1 data type",
                                f"outputs.{i}.dtype_allowed")
                        for o in v:
                            if o not in choices:
                                err(f"{where}: '{o}' (allowed for {k}) is not one of the data type parameter's "
                                    f"choices ({', '.join(choices)})", f"outputs.{i}.dtype_allowed")
                    for k in in_dtypes:
                        if k not in allowed:
                            err(f"{where}: no allowed output data type for Input 1's {k}",
                                f"outputs.{i}.dtype_allowed")
        elif port.dtype_relation == "fixed":
            if port.dtype_fixed not in PORT_DTYPES:
                err(f"{where}: the fixed data type must be one of {', '.join(PORT_DTYPES)}",
                    f"outputs.{i}.dtype_fixed")
        elif port.dtype_relation == "map":
            in_dtypes = op.inputs[0].dtypes if op.inputs else []
            dmap = port.dtype_map
            if not isinstance(dmap, dict) or not dmap:
                err(f"{where}: the data type map is {{input data type: output data type}}",
                    f"outputs.{i}.dtype_map")
            else:
                for k, v in dmap.items():
                    if k not in in_dtypes:
                        err(f"{where}: the data type map has '{k}', which is not an Input 1 data type",
                            f"outputs.{i}.dtype_map")
                    if v not in PORT_DTYPES:
                        err(f"{where}: the data type map's '{v}' (for {k}) must be one of {', '.join(PORT_DTYPES)}",
                            f"outputs.{i}.dtype_map")
                for k in in_dtypes:
                    if k not in dmap:
                        err(f"{where}: the data type map has no output data type for Input 1's {k}",
                            f"outputs.{i}.dtype_map")
        if port.variadic:
            if var_in:
                continue                    # reported above
            if port.split_axis not in STREAM_AXES:
                err(f"{where}: a variadic output splits the channels or the samples", f"outputs.{i}.split_axis")
                continue
            in0 = op.inputs[0] if op.inputs else None
            kept = STREAM_AXES[1 - STREAM_AXES.index(port.split_axis)]
            if in0 is not None and not isinstance(getattr(in0, _axis_field(kept)), str):
                err(f"{where}: a variadic output keeps input0's {kept} axis, which must then be a name "
                    f"(the type relation copies it by name)", f"inputs.0.{_axis_field(kept)}")
            continue
        stream_axis = op.inputs[0].stream_axis if var_in else None
        ref_idx = same_as_input_index(port)
        if ref_idx is not None:
            if ref_idx >= len(op.inputs):
                err(f"{where}: same shape as Input {ref_idx + 1}, but operator only has {len(op.inputs)} input(s)",
                    f"outputs.{i}.same_as_input")
                continue
            ref_in = op.inputs[ref_idx]
            ref_stream_axis = ref_in.stream_axis if ref_in.variadic else None
            if ref_stream_axis in STREAM_AXES:
                err(f"{where}: Input {ref_idx + 1}'s streams differ in their {ref_stream_axis}, so the output cannot be the same "
                    f"as Input {ref_idx + 1}; set its {ref_stream_axis} to 'sum' (all streams together), a number, or a formula",
                    f"outputs.{i}.same_as_input")
                continue
            for label, value, expected in (("channels", port.channels, ref_in.channels),
                                           ("block size", port.block_size, ref_in.block_size)):
                if value != "same" and value != expected:
                    err(f"{where}: same shape as Input {ref_idx + 1}, but its {label} {value!r} is not Input {ref_idx + 1}'s {expected!r}")
            continue
        for axis_key, label, value in (("channels", "number of channels", port.channels),
                                       ("samples", "block size", port.block_size)):
            at[0] = f"outputs.{i}.{_axis_field(axis_key)}"
            if value == "same" and axis_key == stream_axis:
                err(f"{where}: input0's streams differ in their {axis_key}; set the output's {label} "
                    f"to 'sum' (all streams together), a number, or a formula")
                continue
            if value == "sum":
                if not var_in:
                    err(f"{where}: {label} 'sum' (every input stream's together) needs a variadic input")
                continue
            if value == "same" or (is_whole(value) and value > 0):
                continue
            problem = _formula_problem(value, out_names | own_names, per_stream)
            if problem:
                err(f"{where}: {label} '{value}' {problem} "
                    f"(use 'same', a number, or {out_in_names}/config parameters"
                    f"{'; sum for every stream' if var_in else ''})")

    out_only = set(output_only_axes(op)) - {None}
    for name, formula in _solved_axes(op):      # tisp solves it for the output's shape alone
        if name not in out_only:
            err(f"Input 1: '{name}', solved from the computed axis '{formula}', must be one of output 1's axes "
                f"(its channels or block size): tisp solves it to shape the output",
                f"inputs.0.{'channels' if op.inputs[0].channels == formula else 'block_size'}")
    for k, state in enumerate(op.states):
        where = f"State '{state.name}'"
        at[0] = f"states.{k}.size"
        claim(state.name, "State", f"states.{k}.name")
        size, alignment = state_formulas(state)
        _check_size(size, where, size_names, err, per_stream)   # rows * row_length * dtype_size
        at[0] = f"states.{k}.alignment"
        if state.circular is True and str(state.alignment if state.alignment is not None else "").strip() not in ("", "soc_alignment"):
            err(f"{where}: an always-circular state's alignment is its circular block; leave Alignment as soc_alignment")
        elif alignment not in (None, ""):
            _check_size(alignment, f"{where} alignment", size_names, err, per_stream)
        if not _is_circular(state) and (state.circular_size not in (None, "") or state.circular_alignment not in (None, "")):
            err(f"{where}: a circular size or alignment needs circular", f"states.{k}.circular")
        if state.residence not in (None, "l2", "ddr"):
            err(f"{where}: residence must be l2 or ddr", f"states.{k}.residence")
    at[0] = "scratch"
    if op.scratch is not None:
        _check_size(op.scratch, "Scratch", size_names, err, per_stream)
    # Descriptions are written into the node's Doxygen comments, one line each
    texts = [(f"Input {i + 1}", port.description, f"inputs.{i}.description") for i, port in enumerate(op.inputs)]
    texts += [(f"Output {i + 1}", port.description, f"outputs.{i}.description") for i, port in enumerate(op.outputs)]
    texts += [(f"State '{st.name}'", st.description, f"states.{k}.description") for k, st in enumerate(op.states)]
    texts += [("Scratch", op.scratch_description, "scratch_description")]
    texts += [(f"Parameter '{q.name}'", q.tooltip, param_field(q.name, "tooltip"))
              for q in op.build_time_params + op.runtime_params]
    texts += [(f"Config parameter '{cv.name}'", cv.description, param_field(cv.name, "tooltip")) for cv in op.codegen_values]
    for where, text, path in texts:
        if not isinstance(text, str) or "\n" in text or "\r" in text or "*/" in text:
            err(f"{where}: the description must be one line of text without '*/'", path)
    # The SoC's alignment and circular block are written soc_alignment / soc_circular_alignment, never as numbers
    formulas = [(f"{side} {i + 1} {k} formula", getattr(port, f"{k}_formula"), False, f"{lst}.{i}.{k}_formula")
                for side, lst, ports in (("Input", "inputs", op.inputs), ("Output", "outputs", op.outputs))
                for i, port in enumerate(ports) for k in ("size", "pitch")]
    for k, st in enumerate(op.states):
        size, alignment = state_formulas(st)
        formulas += [(f"State '{st.name}' size", size, False, f"states.{k}.size"),
                     (f"State '{st.name}' alignment", alignment, True, f"states.{k}.alignment")]
    formulas.append(("Scratch", op.scratch, False, "scratch"))
    for where, formula, is_alignment, path in formulas:
        hard = _hard_coded_alignment(formula, is_alignment)
        if hard in SOC_CIRCULAR_ALIGNMENTS:
            err(f"{where}: {hard} is the SoC's circular block; write soc_circular_alignment so it follows the SoC", path)
        elif hard is not None:
            err(f"{where}: {hard} is the SoC alignment; write soc_alignment so it follows the SoC", path)

    at[0] = "outputs"
    out_plan = out_dtype_plan(op)
    if out_plan["explicit"]:
        # every output states where its C++ type comes from: its own template parameter, another output's, one fixed type
        for i, (kind, j) in enumerate(out_plan["kinds"]):
            where, src_field = f"Output {i + 1}", f"outputs.{i}.dtype_source"
            port = op.outputs[i]
            if port.variadic:
                err(f"{where}: a variadic output cannot set its C++ type source", src_field)
            elif kind == "bad":
                err(f"{where}: dtype_source '{j}' must be template, fixed or same:<output index>", src_field)
            elif kind == "same":
                if not 0 <= j < len(op.outputs) or j == i or out_plan["kinds"][j][0] != "template":
                    err(f"{where}: 'Same as Output {j + 1}' needs Output {j + 1} to be a template parameter output", src_field)
            elif kind == "template" and port.dtype_relation == "same":
                err(f"{where}: a template parameter output needs its own data type (a parameter, a fixed type or a map), "
                    f"not 'same as Input 1'", f"outputs.{i}.dtype_relation")
            elif kind == "fixed" and port.dtype_relation != "fixed":
                err(f"{where}: a fixed C++ type needs the fixed data type relation", f"outputs.{i}.dtype_relation")
            elif kind == "input" and port.dtype_relation != "same":
                err(f"{where}: choose how its C++ type is set", src_field)
    names = [q.dtype_parameter for q in out_dtype_ports(op)]
    for i, port in enumerate(op.outputs):
        if any(port is q for q in out_dtype_ports(op)) and names.count(port.dtype_parameter) > 1:
            err(f"Output {i + 1}: each template parameter output needs its own data type parameter",
                f"outputs.{i}.dtype_parameter")
    # Each port's buffer formulas: its own memory.input / memory.output entry, over its own axes
    if not var_in:
        for i, port in enumerate(op.inputs):
            names = size_names if i == 0 else (size_names - axis_names) | (set(port.axis_names()) - per_stream)
            for k in ("size", "pitch"):
                at[0] = f"inputs.{i}.{k}_formula"
                if getattr(port, f"{k}_formula") not in (None, ""):
                    _check_size(getattr(port, f"{k}_formula"), f"Input {i + 1} {k} formula", names, err, per_stream)
    if not var_out:
        in_ch, in_smp = op.inputs[0].axis_names() if op.inputs else DEFAULT_AXES
        for i, port in enumerate(op.outputs):
            ref_idx = same_as_input_index(port)
            own = set() if ref_idx is not None else set(output_only_axes(op, i)) - {None}
            if ref_idx is not None and ref_idx < len(op.inputs):
                cur_in_ch, cur_in_smp = op.inputs[ref_idx].axis_names()
                ref_axes = set(op.inputs[ref_idx].axis_names()) - per_stream
            else:
                cur_in_ch, cur_in_smp = in_ch, in_smp
                ref_axes = set()
            for k, extra in (("size", set()), ("pitch", {INPUT_PITCH})):
                at[0] = f"outputs.{i}.{k}_formula"
                fval = getattr(port, f"{k}_formula")
                if fval not in (None, ""):
                    ch = cur_in_ch if ref_idx is not None or port.channels == "same" else port.channels
                    smp = cur_in_smp if ref_idx is not None or port.block_size == "same" else port.block_size
                    if not (k == "size" and is_standard_size(fval, ch, smp, (cur_in_ch, cur_in_smp))):
                        _check_size(fval, f"Output {i + 1} {k} formula",
                                    size_names | own | ref_axes | extra, err, per_stream)

    if op.inplace:
        at[0] = "inplace"
        out = op.outputs[0] if len(op.outputs) == 1 else None
        if len(op.inputs) != 1 or var_in or out is None or out.variadic or var_out:
            err("An in-place operator has exactly one input and one output, neither variadic", "inplace")
        else:
            if not out.same_as_input or same_as_input_index(out) != 0:      # the intake repeats input 1's axes: only the link counts
                err("An in-place operator's output has the shape of its input: tick Same shape as Input 1",
                    "outputs.0.same_as_input")
            if out.dtype_relation != "same" or out.dtype_input not in (None, 0):
                err("An in-place operator's output has the data type of its input: use the same data type relation",
                    "outputs.0.dtype_relation")
            in_ch, in_smp = op.inputs[0].axis_names()
            if not is_standard_size(out.size_formula, in_ch, in_smp) or not is_standard_pitch(out.pitch_formula, in_smp, in_ch):
                err("An in-place operator has no output buffer: leave the output size and pitch formulas blank "
                    "(or the standard ones)", "outputs.0.size_formula")
        if op.scratch is not None:
            err("An in-place operator has no scratch buffer", "scratch")
        if op.bypass:
            err("Bypass copies the input to the output, which is the same buffer in an in-place operator", "bypass")
    if op.bypass:
        at[0] = "bypass"
        claim(BYPASS_PARAM, "Bypass")
        out = op.outputs[0] if len(op.outputs) == 1 else None
        if len(op.inputs) != 1 or var_in or out is None or out.variadic or not out.same_as_input:
            err("Bypass copies the input to the output, so it needs one input and one output "
                "with Same shape as Input 1 ticked")
        elif out.dtype_relation != "same":
            err("Bypass copies the input to the output, so the output's data type must be the same as Input 1's",
                "outputs.0.dtype_relation")

    _check_param_dtype_maps(op, err)

    xy_pads = {}                            # xy_pad name -> [(axis, where, row, parameter)]
    for kind, lst, params, fields in (("Config parameter", "build_time_params", op.build_time_params, op.build_fields),
                                      ("Runtime parameter", "runtime_params", op.runtime_params,
                                       range(len(op.runtime_params)))):
        for p, k in zip(params, fields):
            where = f"{kind} '{p.name}'"
            row = f"{lst}.{k}"
            at[0] = row
            if not _one_line(p.display_name):
                err(f"{where}: its name (the GUI's) must be one line of text", f"{row}.display_name")
            if not _one_line(p.tooltip):
                err(f"{where}: its tooltip must be one line of text", f"{row}.tooltip")
            if p.shape_only and (kind != "Config parameter" or p.array or p.is_variadic_count):
                err(f"{where}: only a Config scalar can be shape-only", f"{row}.shape_only")
            if kind == "Config parameter" and (
                (var_in and (p.name == in_count or getattr(p, "is_variadic_count", None) == "inputs")) or
                (var_out and (p.name == out_count or getattr(p, "is_variadic_count", None) == "outputs"))
            ):
                if p.array:
                    err(f"{where}: variadic stream count cannot be an array", f"{row}.array")
                if p.type not in INTEGER_RANGES:
                    err(f"{where}: variadic stream count must be an integer type", f"{row}.type")
                for label, v, key in (("default", p.value, "value"), ("min", p.min, "min"), ("max", p.max, "max")):
                    if v is not None and not (is_whole(v) and MIN_STREAMS <= v <= MAX_STREAMS):
                        err(f"{where}: {label} {v!r} must be a whole number from {MIN_STREAMS} to {MAX_STREAMS} "
                            f"(a node holds at most {MAX_STREAMS} streams)", f"{row}.{key}")
                continue
            claim(p.name, kind, f"{row}.name")
            if not p.array and is_template_type(p.type) and p.type not in PARAM_TYPES:
                if p.type not in _template_type_ports(op):
                    err(f"{where}: type {p.type} is not a template parameter of this operator "
                        f"(template parameters: {', '.join(_template_type_ports(op)) or 'none'})", f"{row}.type")
                    continue
            elif not p.array and p.type not in PARAM_TYPES:
                err(f"{where}: type must be one of {', '.join(SCALAR_TYPES)}", f"{row}.type")
                continue
            if p.array and is_template_type(p.type) and p.type not in PARAM_TYPES:
                if p.type not in _template_type_ports(op):
                    err(f"{where}: type {p.type} is not a template parameter of this operator "
                        f"(template parameters: {', '.join(_template_type_ports(op)) or 'none'})", f"{row}.type")
                    continue
            elif p.array and p.type not in PARAM_TYPES:
                err(f"{where}: type must be one of {', '.join(PARAM_TYPES)}", f"{row}.type")
                continue
            if p.type == STRING_TYPE:
                if kind == "Runtime parameter":
                    err(f"{where}: a {STRING_TYPE} parameter is build-time only (Config); move it to build_time_params",
                        f"{row}.type")
                    continue
                _check_string_param(p, where, err, row)
                continue
            widgets = ARRAY_WIDGETS if p.array else SCALAR_WIDGETS
            if p.gui_widget not in (None, "") and p.gui_widget not in widgets:
                err(f"{where}: GUI widget must be one of {', '.join(widgets)}"
                    f"{' for an array' if p.array else ''}", f"{row}.gui_widget")
            if p.step is not None:
                if p.gui_widget not in STEP_WIDGETS:
                    err(f"{where}: a step applies to a {', '.join(STEP_WIDGETS[:-1])} or {STEP_WIDGETS[-1]}",
                        f"{row}.step")
                elif not is_number(p.step) or p.step <= 0:
                    err(f"{where}: step must be a positive number", f"{row}.step")
                elif p.type not in ("float", "double") and not is_template_type(p.type) \
                        and not is_whole(p.step):
                    err(f"{where}: step must be a whole number for {p.type}", f"{row}.step")
            if p.array and p.type not in ARRAY_TYPES and not is_template_type(p.type):
                err(f"{where}: an array must be one of {', '.join(ARRAY_TYPES)}", f"{row}.type")
                continue
            # A file_picker array's values come from a .csv file: no default needed, and no min / max
            file_picker = p.array and p.gui_widget == "file_picker"
            if p.value is None and not file_picker:
                err(f"{where}: a default value is required", f"{row}.value")
                continue
            element_ok, element = _element_check(p.type)
            if file_picker and (p.min is not None or p.max is not None):
                err(f"{where}: a file_picker array takes its values from a .csv file, so it has no min / max",
                    f"{row}.{'min' if p.min is not None else 'max'}")
                continue
            if not _check_range(p, where, element_ok, element, err, row):
                continue
            _check_widget_fields(p, where, err, row, xy_pads)
            _check_conditional_disable(op, p, where, err, row)
            if not p.array:
                if isinstance(p.value, list) or not element_ok(p.value):
                    err(f"{where}: default value must be {element}", f"{row}.value")
                else:
                    _check_choices(op, p, where, err, row)
                continue
            if p.choices and p.gui_widget not in CHOICE_WIDGETS:
                err(f"{where}: an array's choices are for a dropdown, checkbox, toggle or radio", f"{row}.choices")
            elif p.gui_widget in CHOICE_WIDGETS and (p.choices or p.gui_widget != "checkbox"):
                _check_choices(op, p, where, err, row)
            at[0] = f"{row}.size"
            if p.size in (None, ""):
                err(f"{where}: an array needs a size")
            elif "" in _array_axes(p):
                err(f"{where}: size '{p.size}' has an empty axis")
            elif not (is_whole(p.size) and p.size > 0):
                problem = _formula_problem(array_count(p), shape_names | own_names, per_stream)
                if problem:
                    err(f"{where}: size '{p.size}' {problem}")
            at[0] = f"{row}.value"
            if p.value is None:
                pass                        # a file_picker array
            elif isinstance(p.value, list):
                flat_values = _leaves(p.value)
                if not flat_values or not all(element_ok(v) for v in flat_values):
                    err(f"{where}: every default value must be {element}")
                elif is_whole(p.size) and len(flat_values) != p.size:
                    err(f"{where}: {len(flat_values)} default values given but size is {p.size}")
            elif not element_ok(p.value):
                err(f"{where}: default value must be {element} (used for every element), or a list of them")

    _check_xy_pairs(xy_pads, err)

    # Codegen config parameters: Config fields (their names) set from a literal or a formula, as fir's enableMMA
    value_names = size_names | own_names | {f"{q.name}_{k}" for q in op.build_time_params + op.runtime_params
                                            if q.array for k in ("size", "ndim")}
    for cv, k in zip(op.codegen_values, op.codegen_fields):
        where = f"Config parameter '{cv.name}' (codegen)"
        row = f"build_time_params.{k}"
        at[0] = f"{row}.value"
        claim(cv.name, "Config parameter", f"{row}.name")
        if cv.array:
            err(f"{where}: an array cannot be codegen; codegen sets one value", f"{row}.array")
            continue
        if cv.type not in CODEGEN_VALUE_TYPES:
            err(f"{where}: type must be one of {', '.join(CODEGEN_VALUE_TYPES)}", f"{row}.type")
        if cv.value is None or cv.value == "":
            err(f"{where}: a value is required (a number, true / false, or a formula)")
        elif isinstance(cv.value, bool):
            if cv.type != "bool":
                err(f"{where}: true / false is a bool value", f"{row}.type")
        elif is_number(cv.value):
            if cv.type == "bool" or (cv.type != "float" and not is_whole(cv.value)):
                err(f"{where}: {cv.value} is not a {cv.type} value")
        else:
            problem = _formula_problem(cv.value, value_names, per_stream)
            if problem:
                err(f"{where}: value '{cv.value}' {problem}")
    if op.code is not None:
        bad = [u for u in op.code.uses if u not in CODE_LIBRARIES]
        if bad:
            err(f"Code: library '{bad[0]}' must be one of {', '.join(CODE_LIBRARIES)}", "code.uses")
        for name in _CODE_BODY_FIELDS:
            problem = _code_body_problem(getattr(op.code, name, ""))
            if problem:
                err(f"Code: {name} {problem}", f"code.{name}")
    if not isinstance(op.uses_handle, bool):
        err("Handle: uses_handle must be true or false", "uses_handle")
    # The kernel handle: a state named 'handle' is the member _handle too, and so may be a name of the file-level code
    handle_states = [i for i, st in enumerate(op.states) if st.name == "handle"]
    if has_handle(op):
        for i in handle_states:
            err("State 'handle': _handle is the node's kernel handle; give the state another name", f"states.{i}.name")
    elif op.code is not None and not handle_states and not _names_handle(op.code.includes):
        for name in _CODE_BODY_FIELDS:
            text = getattr(op.code, name, "")
            if _names_handle(text) and not _declares_handle(text):
                err(f"Code: {name} uses _handle, which the node does not declare; set Handle to Yes (uses_handle)",
                    f"code.{name}")
    if op.library_generation is not None:
        if not library_rule(op.library, "own_makefile"):
            err("Library generation: only a custom library node is built by its own makefile", "library_generation")
        for device, val in op.library_generation.lib_files.items():
            if device not in op.supported_devices:
                err(f"Library generation: library file for '{device}', which is not a supported device",
                    f"library_generation.lib_files.{device}")
            paths = val if isinstance(val, list) else [val]
            if not paths or not all(isinstance(p, str) and p.strip() for p in paths):
                err(f"Library generation: lib_files['{device}'] must be a non-empty string or list of non-empty strings",
                    f"library_generation.lib_files.{device}")
        for device, val in getattr(op.library_generation, "host_lib_files", {}).items():
            if device not in op.supported_devices:
                err(f"Library generation: host library file for '{device}', which is not a supported device",
                    f"library_generation.host_lib_files.{device}")
            paths = val if isinstance(val, list) else [val]
            if not paths or not all(isinstance(p, str) and p.strip() for p in paths):
                err(f"Library generation: host_lib_files['{device}'] must be a non-empty string or list of non-empty strings",
                    f"library_generation.host_lib_files.{device}")
        hp = op.library_generation.header_paths
        if not isinstance(hp, list) or not all(isinstance(p, str) and p.strip() for p in hp):
            err("Library generation: header_paths must be a list of non-empty strings",
                "library_generation.header_paths")
    if library_rule(op.library, "one_stream_per_port") or library_rule(op.library, "plain_states"):
        # e.g. the custom library node: one stream per port, plain states, cleared on reset
        for side in ("inputs", "outputs"):
            for i, port in enumerate(getattr(op, side)):
                if port.variadic and library_rule(op.library, "one_stream_per_port"):
                    err(f"{side[:-1].title()} {i + 1}: a custom library operator has no multi-port {side[:-1]}",
                        f"{side}.{i}.variadic")
        for k, st in enumerate(op.states):
            if st.circular and library_rule(op.library, "plain_states"):
                err(f"State '{st.name}': a custom library operator has no circular buffer", f"states.{k}.circular")
            if not st.clear_on_reset:
                err(f"State '{st.name}': a custom library operator clears every state on reset",
                    f"states.{k}.clear_on_reset")
        # No TISP SDK model or case table exists for a custom library node: no Testing section
        if op.pyeval is not None:
            err("Pyeval reference: a custom library operator has none (no TISP SDK model); leave it out", "pyeval")
        if op.sdk_cases is not None:
            err("SDK cases: a custom library operator has none (no TISP SDK case table); leave them out",
                "sdk_cases")
        if op.tolerance is not None:
            err("Tolerance: a custom library operator has no signal chain tests; leave it out", "tolerance")
        if op.signal_chain is not None:
            err("Signal chain: a custom library operator has no signal chain tests; leave it out", "signal_chain")
    else:
        if op.pyeval is not None:
            _check_pyeval(op.pyeval, err)
        if op.sdk_cases is not None:
            _check_sdk_cases(op.sdk_cases, err)
        if op.tolerance is not None:
            _check_tolerance(op, err)
        if op.signal_chain is not None:
            _check_signal_chain(op, err)
    if op.shape_helpers is not None:
        _check_axes(op, err)
    return problems


STRING_WIDGETS = ("text_input", "textbox")


def _check_string_param(p, where, err, row):
    """A text parameter (string, a const char* field): a scalar whose default is literal text. It takes no array, range, choices,
    dtype map or numeric widget; the text is written as a C string literal, never evaluated."""
    for flag, label in ((p.array, "array"), (p.min is not None, "min"), (p.max is not None, "max"),
                        (p.step is not None, "step"), (p.choices, "choices"), (p.dtype_map_spec, "dtype_map_spec"),
                        (p.conditional_disable, "conditional_disable")):
        if flag:
            err(f"{where}: a {STRING_TYPE} text parameter is a plain scalar and takes no {label}",
                f"{row}.{label}")
    if p.gui_widget not in (None, "") and p.gui_widget not in STRING_WIDGETS:
        err(f"{where}: GUI widget must be one of {', '.join(STRING_WIDGETS)} for text", f"{row}.gui_widget")
    if not isinstance(p.value, str):
        err(f"{where}: default value must be text", f"{row}.value")


def _check_range(p, where, element_ok, element, err, row=None):
    """min / max are values of the parameter's type, min <= max, and every default is in range.
    Returns False when the range itself is wrong (the default is then not checked). row: the parameter's
    Operator Spec path, for the fields err is given."""
    at = (lambda key: f"{row}.{key}") if row else (lambda key: None)
    bounds = [(label, v) for label, v in (("min", p.min), ("max", p.max)) if v is not None]
    if not bounds:
        return True
    if p.type == "bool":
        err(f"{where}: a bool takes no min / max", at(bounds[0][0]))
        return False
    if p.gui_widget in ("dropdown", "toggle", "radio"):
        err(f"{where}: a {p.gui_widget} takes no min / max; its choices are the allowed values", at(bounds[0][0]))
        return False
    ok = True
    for label, value in bounds:
        if not element_ok(value):
            err(f"{where}: {label} must be {element}", at(label))
            ok = False
    if ok and p.min is not None and p.max is not None and p.min > p.max:
        err(f"{where}: min {p.min} is greater than max {p.max}", at("min"))
        ok = False
    if ok and p.value is not None:
        values = _leaves(p.value)
        if all(is_number(v) for v in values):
            outside = [v for v in values if (p.min is not None and v < p.min) or (p.max is not None and v > p.max)]
            if outside:
                err(f"{where}: default value {outside[0]} is outside [{p.min}, {p.max}]", at("value"))
    return ok


def _check_widget_fields(p, where, err, row, xy_pads):
    """The fields of p's widget: a range widget's min and max, precision, a polar_pad's span and targets,
    and an xy_pad's pad name and axis (collected in xy_pads for _check_xy_pairs). The fields of
    another widget are reported."""
    at = lambda key: f"{row}.{key}"
    w = p.gui_widget
    if w in RANGE_WIDGETS and (p.min is None or p.max is None):
        err(f"{where}: a {w} needs a min and a max", at("min" if p.min is None else "max"))
    if p.precision is not None and not (is_whole(p.precision) and 0 <= p.precision <= 15):
        err(f"{where}: precision must be a whole number of decimal places from 0 to 15", at("precision"))
    for key in ("xy_pad", "xy_axis", "xy_labels", "xy_corners"):
        if getattr(p, key) not in (None, "", []) and w != "xy_pad":
            err(f"{where}: {key} applies to an xy_pad widget", at(key))
    if p.polar_targets not in (None, {}) and w != "polar_pad":
        err(f"{where}: polar_targets applies to a polar_pad widget", at("polar_targets"))
    if w == "polar_pad" and is_number(p.min) and is_number(p.max) and p.max - p.min > POLAR_SPAN:
        err(f"{where}: a polar_pad's min and max are angles at most {POLAR_SPAN} degrees apart", at("max"))
    if w == "polar_pad" and p.polar_targets not in (None, {}):
        if not isinstance(p.polar_targets, dict) or not all(
                isinstance(k, str) and k.strip() and _one_line(k) and is_number(v) and not isinstance(v, bool)
                for k, v in p.polar_targets.items()):
            err(f"{where}: polar_targets maps each target name to its angle in degrees", at("polar_targets"))
    for key, kind, item in (("gui_columns", list, str), ("gui_stage_configs", list, dict),
                            ("gui_grouping", dict, None), ("gui_validate", list, dict)):
        value = getattr(p, key)
        if value in (None, [], {}):
            continue
        label = {"gui_columns": "columns", "gui_stage_configs": "stageConfigs", "gui_grouping": "grouping",
                 "gui_validate": "validate"}[key]
        if not isinstance(value, kind) or (item and not all(isinstance(v, item) for v in value)):
            err(f"{where}: gui {label} must be {'an object' if kind is dict else 'a list of ' + ('text' if item is str else 'objects')}", at(key))
    if p.gui_columns and w != "table":
        err(f"{where}: columns applies to a table widget", at("gui_columns"))
    if p.kernel_layout not in (None, ""):
        if not p.array or p.codegen:
            err(f"{where}: kernel_layout applies to a coefficient array", at("kernel_layout"))
        else:
            known = kernel_layouts()
            if known is not None and p.kernel_layout not in known:
                err(f"{where}: kernel_layout '{p.kernel_layout}' is not one of {', '.join(known)}", at("kernel_layout"))
    if w != "xy_pad":
        return
    if not isinstance(p.xy_pad, str) or not p.xy_pad.strip() or not _one_line(p.xy_pad):
        err(f"{where}: an xy_pad needs its pad name (xy_pad), the same on its x and y parameters", at("xy_pad"))
        return
    if p.xy_axis not in XY_AXES:
        err(f"{where}: xy_axis must be x or y", at("xy_axis"))
        return
    if p.xy_labels not in (None, []) and not (
            isinstance(p.xy_labels, list) and len(p.xy_labels) == 2
            and all(isinstance(t, str) and t.strip() and _one_line(t) for t in p.xy_labels)):
        err(f"{where}: xy_labels names the [min end, max end] of the axis: two labels", at("xy_labels"))
    if p.xy_corners not in (None, False, True):
        err(f"{where}: xy_corners is true or false", at("xy_corners"))
    elif p.xy_corners and p.xy_axis != "x":
        err(f"{where}: xy_corners is set on the pad's x parameter", at("xy_corners"))
    xy_pads.setdefault(p.xy_pad.strip(), []).append((p.xy_axis, where, row, p))


def _check_xy_pairs(xy_pads, err):
    """Each xy_pad sets two parameters: one x and one y; corner boxes need zone labels on both axes."""
    for pad, members in xy_pads.items():
        axes = sorted(axis for axis, *_ in members)
        if axes != ["x", "y"]:
            _, where, row, _ = members[-1]
            err(f"{where}: xy_pad '{pad}' needs one x and one y parameter (it has "
                f"{', '.join(axes) if axes else 'none'})", f"{row}.xy_axis")
            continue
        if any(q.xy_corners for *_, q in members) and not all(q.xy_labels for *_, q in members):
            _, where, row, _ = next(m for m in members if m[0] == "x")
            err(f"{where}: xy_corners needs xy_labels on both axes of xy_pad '{pad}'", f"{row}.xy_corners")


def is_whole_template(op, p):
    """Whether a scalar typed by a template parameter (T, T<k>, TOut, TOut<k>) only ever takes whole-number data types
    (int8 ... uint64, bool): every data type of the input it follows, or of the templated output's data type choices.
    A dropdown, toggle or radio may then list its values whatever the port's dtype."""
    if p.array or not is_template_type(p.type):
        return False
    if p.type.startswith("TOut"):
        k = next((i for i in out_dtype_plan(op)["templates"] if _out_type_name(op, i) == p.type), None)
        dtypes = out_dtype_types(op, op.outputs[k]) if k is not None else []
    else:
        k = next((i for i in range(len(op.inputs)) if dtype_plan(op)["kinds"][i][0] == "template"
                  and input_type_name(op, i) == p.type), None)
        dtypes = list(op.inputs[k].dtypes) if k is not None else []
    return bool(dtypes) and all(d in SCALAR_DTYPE_NAMES and DTYPE_TABLES.cpp_type(d) in DROPDOWN_TYPES for d in dtypes)


def _check_choices(op, p, where, err, row=None):
    """A dropdown, checkbox, toggle or radio lists its choices, and the default is one of them;
    a toggle has exactly two (off, on)."""
    at = (lambda key: f"{row}.{key}") if row else (lambda key: None)
    allowed = p.gui_widget in CHOICE_WIDGETS
    if p.choices and not allowed:
        err(f"{where}: choices are only used by dropdown, checkbox, toggle and radio widgets", at("choices"))
        return
    if not allowed:
        return
    if p.gui_widget == "checkbox" and not p.choices:
        return
    if p.type not in DROPDOWN_TYPES and not is_whole_template(op, p):
        err(f"{where}: a {p.gui_widget} needs a whole-number type ({', '.join(DROPDOWN_TYPES)})", at("gui_widget"))
        return
    if not p.choices:
        if p.type != "bool":
            err(f"{where}: a {p.gui_widget} needs its choices (value -> label)", at("choices"))
        return
    if not isinstance(p.choices, dict):
        err(f"{where}: choices must map each value to its label", at("choices"))
        return
    element_ok, element = _element_check(p.type)
    keys = []
    for key, label in p.choices.items():
        try:
            value = int(str(key).strip())
        except ValueError:
            value = None
        if value is None or not element_ok(value):
            err(f"{where}: choice value '{key}' must be {element}", at("choices"))
        elif not isinstance(label, str) or not label.strip():
            err(f"{where}: choice {key} needs a label", at("choices"))
        elif "\n" in label or "\r" in label or "*/" in label:
            err(f"{where}: choice {key}'s label must be one line of text without '*/'", at("choices"))
        else:
            keys.append(value)
    if p.type == "bool" and keys and sorted(keys) != [0, 1]:
        err(f"{where}: a bool {p.gui_widget}'s choices must be exactly 0 and 1", at("choices"))
    if p.gui_widget == "toggle" and len(p.choices) != 2:
        err(f"{where}: a toggle needs exactly two choices (the lower is off, the higher on)", at("choices"))
    values = _leaves(p.value)
    bad = next((v for v in values if v is not None and is_number(v) and int(v) not in keys), None)
    if keys and bad is not None:
        err(f"{where}: default value {bad} is not one of the choices", at("value"))


def _hard_coded_alignment(formula, is_alignment):
    """The SoC alignment (or circular block) formula writes as a number, or None: the SoC alignment as the
    alignment itself (a number, or a branch of a conditional) when is_alignment and as align_up's alignment,
    and the circular block as the least size of max(<block>, pow2_ceil(bytes)). A plain 512 alignment is not
    a circular block, so it stays a number."""
    if is_whole(formula):
        return formula if is_alignment and formula in SOC_ALIGNMENTS else None
    try:
        tree = ast.parse(str(formula), mode="eval").body
    except SyntaxError:
        return None                         # the formula checks report it
    spots, branches = [], [tree] if is_alignment else []     # (node, the numbers it must not be)
    while branches:                         # each branch of a conditional alignment
        n = branches.pop(0)
        spots.append((n, SOC_ALIGNMENTS))
        if isinstance(n, ast.IfExp):
            branches += [n.body, n.orelse]
    for n in ast.walk(tree):
        if isinstance(n, ast.Call) and isinstance(n.func, ast.Name):
            if n.func.id == "align_up" and len(n.args) == 2:
                spots.append((n.args[1], SOC_ALIGNMENTS))
            elif n.func.id == "max" and any(isinstance(a, ast.Call) and isinstance(a.func, ast.Name)
                                            and a.func.id == "pow2_ceil" for a in n.args):
                spots += [(a, SOC_CIRCULAR_ALIGNMENTS) for a in n.args]
    hard = [n.value for n, values in spots if isinstance(n, ast.Constant) and is_whole(n.value) and n.value in values]
    return hard[0] if hard else None


def _check_size(size, where, names, err, per_stream=()):
    if isinstance(size, int) and not isinstance(size, bool):
        if size <= 0:
            err(f"{where}: size must be a positive number of bytes")
        return
    if not isinstance(size, str) or not size.strip():
        err(f"{where}: size is required (bytes or a byte formula)")
        return
    problem = _formula_problem(size, names, per_stream)
    if problem:
        err(f"{where}: size '{size}' {problem}")


def variadic_sides(op):
    """(variadic input, variadic output): whether op's input / output side is variadic."""
    return any(p.variadic for p in op.inputs), any(p.variadic for p in op.outputs)


def _axis_field(axis):
    """The port field of an intake axis name: channels -> channels, samples -> block_size."""
    return "channels" if axis == "channels" else "block_size"


def per_stream_names(op):
    """Names that are per-stream lists in formulas: a variadic input's axis that differs per
    stream, and the dims that may hold it or a variadic output's split axis (which dim does
    depends on layout)."""
    var_in, var_out = variadic_sides(op)
    names = set()
    if var_in and op.inputs[0].stream_axis in STREAM_AXES:
        names |= {op.inputs[0].axis_names()[STREAM_AXES.index(op.inputs[0].stream_axis)], "dim0", "dim1"}
    if var_out:
        names |= {"out_dim0", "out_dim1"}
    return names


def variadic_count_name(op: CustomOperator, side: str) -> str:
    """The parameter name counting streams for a variadic side (num_inputs or num_outputs by default)."""
    if side == "inputs" and op.inputs and getattr(op.inputs[0], "count_param", None):
        return op.inputs[0].count_param
    if side == "outputs" and op.outputs and getattr(op.outputs[0], "count_param", None):
        return op.outputs[0].count_param
    for p in op.build_time_params:
        if getattr(p, "is_variadic_count", None) == side:
            return p.name
    return VARIADIC_COUNT[side]


def _count_names(op):
    var_in, var_out = variadic_sides(op)
    names = set()
    if var_in:
        names.add(variadic_count_name(op, "inputs"))
    if var_out:
        names.add(variadic_count_name(op, "outputs"))
    return names


def variadic_spec(layouts, side, count_name, channels, samples):
    """shape_spec of a variadic port: its stream count, then each stream's axes."""
    return {"is_variadic": True, "total_elements": count_name, **shape_spec(layouts, channels, samples)}


def count_constant(side, index, count_name, param_obj=None, stream_list=None):
    """The construction constant counting a variadic side's streams."""
    name = count_name
    what = f"Number of {side[:-1]} streams (ports)"
    how = ("; set by how many inputs are connected" if side == "inputs"
           else f"; {stream_list}, when given, sets it" if stream_list else "")
    default_val = 2
    c_min, c_max = MIN_STREAMS, MAX_STREAMS
    desc = what + how + "."
    widget = "textbox"
    enum_dict = None
    step_val = None
    if param_obj is not None:
        if param_obj.value is not None:
            default_val = param_obj.value
        if param_obj.min is not None:
            c_min = param_obj.min
        if param_obj.max is not None:
            c_max = param_obj.max
        if param_obj.gui_widget:
            widget = param_obj.gui_widget
        if widget == "dropdown":
            if param_obj.choices:
                enum_dict = {str(k): str(v) for k, v in param_obj.choices.items()}
            else:
                enum_dict = {str(k): str(k) for k in range(int(c_min), int(c_max) + 1)}
        elif widget in ("slider", "counter"):
            step_val = int(param_obj.step) if param_obj.step is not None else 1

    mapped_widget = widget if widget in ("dropdown", "slider", "counter") else "text_input"
    gui = {"widget": mapped_widget, "tooltip": desc}
    if param_obj is not None and (param_obj.tooltip or "").strip():     # the operator's own text
        gui["tooltip"] = param_obj.tooltip.strip()
    if step_val is not None:
        gui["step"] = step_val
    # Named as the SDK's concat and split name it, unless its parameter has a name of its own
    shown = (param_obj.display_name or "").strip() if param_obj else ""
    res = {"relay_input_index": index, "name": shown or f"{side[:-1].capitalize()} Ports",
           "parameter_name": name,
           "dtype": "int32", "default": default_val, "constraints": {"min": c_min, "max": c_max},
           "gui": gui}
    if enum_dict is not None:
        res["enum"] = enum_dict
    return res


def stream_list_param(split_axis, axis_name, count_name, description=""):
    """The config param listing each output stream's extent on the split axis (split's out_channels_list)."""
    param_name = VARIADIC_LISTS[split_axis]
    name = VARIADIC_LIST_NAMES[split_axis]
    text = (f"{split_axis.capitalize()} of each output stream; they add up to the input's {axis_name}. "
            f"Not set: the {axis_name} are divided evenly between {count_name} streams.")
    text = (description or "").strip() or text
    return {"name": name, "parameter_name": param_name, "dtype": "int32",
            "default": 1, "shape_spec": f"[{count_name}]", "gui": {"widget": "table", "tooltip": text}}


def shape_spec(layouts, channels, samples):
    """Interleaved [samples, channels] and planar [channels, samples], for the given layouts."""
    spec = {}
    for layout in LAYOUTS:
        if layout in layouts:
            spec[layout] = [samples, channels] if layout == "interleaved" else [channels, samples]
    return spec


# Names that cannot be an array's own axis: functions and Python words in formulas.
_NOT_AXES = FORMULA_FUNCS | {"and", "or", "not", "if", "else", "True", "False", "None"}


def split_axes(text):
    """text split at its top-level commas: "max(a, b), c" -> ["max(a, b)", "c"]."""
    axes, depth, axis = [], 0, ""
    for ch in str(text):
        depth += 1 if ch == "(" else -1 if ch == ")" else 0
        if ch == "," and depth == 0:
            axes.append(axis.strip())
            axis = ""
        else:
            axis += ch
    return axes + [axis.strip()]


def _array_axes(p):
    """An array parameter's axes (its size, or each comma-separated axis)."""
    return [p.size] if not isinstance(p.size, str) else split_axes(p.size)


def array_count(p):
    """An array parameter's element count: its size, or the product of its axes."""
    axes = _array_axes(p)
    if len(axes) == 1:
        return p.size
    try:
        trees = [_tree(ast.parse(a, mode="eval")) for a in axes]
    except SyntaxError:
        return " * ".join(f"({a})" for a in axes)   # the formula checks report it
    product = trees[0]
    for t in trees[1:]:
        product = {"t": "bin", "op": "Mult", "left": product, "right": t}
    return unparse_formula(product)


def array_shape(p):
    return f"[{', '.join(str(a) for a in _array_axes(p))}]"


def _own_axes(op):
    """(axis, parameter) of each array axis nothing else defines, first use first: the array's own
    extent, which tisp binds from its tensor's shape (tisp.common.descriptor_context.bind_embedded_dims;
    a missing leading axis is 1), as fir's coeffs [num_coeff_channels, num_taps]: a derived axis when it is
    the array's only one. A node that needs it takes it from a codegen config parameter of that name."""
    known = set(FORMULA_NAMES) | set(op.inputs[0].axis_names() if op.inputs else DEFAULT_AXES) | _count_names(op)
    known |= {q.name for q in op.build_time_params + op.runtime_params}
    own = {}
    for q in op.build_time_params + op.runtime_params:
        if q.array and isinstance(q.size, str):
            for a in _array_axes(q):
                if IDENTIFIER.match(a) and a not in known and a not in own and a not in _NOT_AXES:
                    own[a] = q.name
    return list(own.items())


_SAME_SOURCE = re.compile(r"same:(\d+)\Z")


def dtype_plan(op):
    """How each input gets its C++ type: {"kinds": [(kind, j)], "primary": p, "templates": [k, ...]}. kind is
    "template" (an input of its own template parameter), "same" (shares template input j's parameter), "fixed" (one
    data type) or "bad" (dtype_source is not one of those; j is the text). Inputs with no dtype_source are derived
    from template_input (the older form): that input is the template, one that has its data types is "same", the
    rest "fixed". The primary template input (T) is the lowest-index template input."""
    n = len(op.inputs)
    t0 = op.template_input if isinstance(op.template_input, int) and not isinstance(op.template_input, bool) \
        and 0 <= op.template_input < n else 0
    kinds = [None] * n
    explicit = any(p.dtype_source is not None for p in op.inputs)
    for k, port in enumerate(op.inputs):
        s = port.dtype_source
        if s is None:
            continue
        m = _SAME_SOURCE.match(s) if isinstance(s, str) else None
        kinds[k] = ("template", None) if s == "template" else ("fixed", None) if s == "fixed" \
            else ("same", int(m.group(1))) if m else ("bad", s)
    templates = [k for k, kd in enumerate(kinds) if kd and kd[0] == "template"]
    primary = min(templates) if templates else t0
    # Every input fixed: the class is still template <T> (as every SDK node and descriptor: template_from names
    # signal_inputs[k].dtype), instantiated for the one type of the template_input (input 1 by default)
    if n and (not explicit or not templates):
        kinds[primary] = ("template", None)
    for k, port in enumerate(op.inputs):
        if kinds[k] is None:
            same = op.inputs and k != primary and set(port.dtypes) == set(op.inputs[primary].dtypes)
            kinds[k] = ("same", primary) if same else ("fixed", None)
    templates = [k for k, kd in enumerate(kinds) if kd[0] == "template"]
    if not templates and not explicit and kinds:
        templates = [primary]
    return {"kinds": kinds, "primary": primary, "templates": templates, "explicit": explicit}


def input_root(op, k):
    """The template input whose C++ type input k has (itself, or the one it shares), None for a fixed input."""
    kind, j = dtype_plan(op)["kinds"][k]
    return k if kind == "template" else j if kind == "same" and isinstance(j, int) else None


def template_inputs(op):
    return dtype_plan(op)["templates"]


def fixed_port_dtype(op, port):
    """An input's one fixed data type (dtype_source "fixed", or derived: it differs from the template input's),
    else None."""
    k = next((i for i, p in enumerate(op.inputs) if p is port), None)
    if k is None or dtype_plan(op)["kinds"][k][0] != "fixed":
        return None
    return port.dtypes[0] if len(set(port.dtypes)) == 1 else None


def input_type_name(op, k):
    """Input k's C++ type in the node: T (the primary template input's and its sharers'), T<j> (another template
    input j's and its sharers'), or its fixed C++ type's dtype (None for a fixed input)."""
    root = input_root(op, k)
    return None if root is None else "T" if root == dtype_plan(op)["primary"] else f"T{root}"


def is_standard_size(formula, ch_name, smp_name, in_axes=None):
    """Whether formula is the default channels * samples * dtype_size. in_axes: input 0's (channels, samples) names,
    for an output axis that is the 'sum' of the inputs' (written sum(<input axis>))."""
    if not formula:
        return True
    f = "".join(str(formula).split())
    if in_axes:
        ch_name = f"sum({in_axes[0]})" if ch_name == "sum" else ch_name
        smp_name = f"sum({in_axes[1]})" if smp_name == "sum" else smp_name
    candidates = {
        "dim0*dim1*dtype_size", "dim1*dim0*dtype_size",
        "out_dim0*out_dim1*dtype_size", "out_dim1*out_dim0*dtype_size",
        f"{ch_name}*{smp_name}*dtype_size", f"{smp_name}*{ch_name}*dtype_size",
        f"{ch_name}*{smp_name}*out_dtype_size", f"{smp_name}*{ch_name}*out_dtype_size",
        f"out_dim0*{smp_name}*dtype_size", f"{smp_name}*out_dim0*dtype_size",
        f"{ch_name}*out_dim1*dtype_size", f"out_dim1*{ch_name}*dtype_size",
        f"out_dim0*{smp_name}*out_dtype_size", f"{smp_name}*out_dim0*out_dtype_size",
        f"{ch_name}*out_dim1*out_dtype_size", f"out_dim1*{ch_name}*out_dtype_size",
    }
    return f in candidates


def is_standard_pitch(formula, smp_name, ch_name):
    if not formula:
        return True
    f = "".join(str(formula).split())
    # The row is dim1; an axis name is the row in one layout only, so it goes through _axes_to_dims like any formula.
    return f in ("dim1*dtype_size", "out_dim1*dtype_size")


# The signal chain generator's blocks: test.tolerance (tolerance of chains with integer I/O, distinct from the
# sdk_cases `tolerance`) and test.signal_chain (the test value rules): the same keys in every descriptor, in
# this order, null / 0 / {} where they do not apply. `stateful` may be declared in test.signal_chain; the other traits
# are not in them: the generator measures them on the pyeval reference or derives them (the signal chain generator's measured.py).
TOLERANCE_DEFAULTS = {"lsb": 0, "scale_param": None}
# the order of test.signal_chain's keys in a descriptor
SIGNAL_CHAIN_ORDER = ("category", "ranges", "spectrum_role", "conversions", "stateful", "dru_offloaded", "internal", "max_channels", "input_range")

VALUE_GENERATOR_FILES = [TOOL_DIR / "descriptors" / name
                         for name in ("value_generators.py", "operator_value_generators.py")]


def _literal(node, consts, where, what):
    """The Python literal a decorator argument holds: a constant, a tuple / list of them, or a module-level
    name assigned one (value_generators.py: DESCRIPTOR_GENERATOR)."""
    if isinstance(node, ast.Name) and node.id in consts:
        return consts[node.id]
    try:
        return ast.literal_eval(node)
    except ValueError:
        raise ValueError(f"{where}: the {what} of @value_generator must be a literal (or a module-level name "
                         f"assigned one) so the custom operator tool can read it without importing the generator")


def parse_value_generators(sources) -> dict:
    """The @value_generator(...) registrations in the given (file name, source text) pairs, read with ast (the
    generator's package loads TVM, which this tool does not): {"generators": the general ones, "internal": the names
    a rule may not use, "functions": the operator-specific ones}, in registration order, each with the keys it
    needs / optional, and `sampled` / `modifiers` for a generator."""
    generators, internal, functions = [], [], []
    for file_name, text in sources:
        tree = ast.parse(text, filename=file_name)
        consts = {}
        for node in tree.body:
            if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name):
                try:
                    consts[node.targets[0].id] = ast.literal_eval(node.value)
                except ValueError:
                    continue          # not a literal: no decorator may name it (_literal reports it)
        for node in tree.body:
            for deco in getattr(node, "decorator_list", []):
                if not (isinstance(deco, ast.Call) and isinstance(deco.func, ast.Name) and deco.func.id == "value_generator"):
                    continue
                where = f"{file_name}:{deco.lineno}"
                if not deco.args:
                    raise ValueError(f"{where}: @value_generator needs the generator's name as its first argument")
                name = _literal(deco.args[0], consts, where, "name")
                opts = {k.arg: _literal(k.value, consts, where, k.arg) for k in deco.keywords}
                unknown = set(opts) - {"needs", "optional", "sampled", "operator_specific", "internal"}
                if unknown:
                    raise ValueError(f"{where}: unknown @value_generator argument(s) {', '.join(sorted(unknown))}")
                needs, optional = list(opts.get("needs", ())), list(opts.get("optional", ()))
                if opts.get("operator_specific"):
                    functions.append({"name": name, "needs": needs, "optional": optional})
                elif opts.get("internal"):
                    internal.append(name)
                else:
                    sampled = bool(opts.get("sampled"))
                    generators.append({"name": name, "needs": needs, "optional": optional, "sampled": sampled,
                                       "modifiers": _value_rules().allowed_modifiers(sampled)})
    return {"generators": generators, "internal": internal, "functions": functions}


_VALUE_GENERATORS = {}


def _value_generators_data() -> dict:
    """The value generators as parse_value_generators reads them from the generator's own files, once per process."""
    if not _VALUE_GENERATORS:
        _VALUE_GENERATORS.update(parse_value_generators((p.name, p.read_text()) for p in VALUE_GENERATOR_FILES))
    return _VALUE_GENERATORS


def value_generators() -> dict:
    """The general value generators (name -> needs / optional / sampled / modifiers); operator_specific
    among them, which runs one of value_functions()."""
    return {g["name"]: g for g in _value_generators_data()["generators"]}


def value_functions() -> dict:
    """The operator-specific functions (name -> needs / optional) a rule names as
    {"generator": "operator_specific", "function": "<name>", ...}."""
    return {f["name"]: f for f in _value_generators_data()["functions"]}


def _value_rules():
    """The signal chain generator's dependency-free rule checks (descriptors/value_rules.py)."""
    from descriptors import value_rules
    return value_rules


def _value_rule_problem(rule: dict) -> Optional[str]:
    """The signal chain generator's own check of a value rule (unknown generator, a key it needs or
    does not read), applied to the exported generator metadata."""
    return _value_rules().rule_problem(rule, value_generators(), value_functions(),
                                       _value_generators_data()["internal"])


def _array_rule_inputs(op):
    """(array parameters with their descriptor-like entry, the value rules, the scalar parameters' rules)
    for the value rule checks that follow."""
    sc = op.signal_chain if isinstance(op.signal_chain, dict) else {}
    values = sc.get("ranges") if isinstance(sc.get("ranges"), dict) else {}
    params = op.build_time_params + op.runtime_params
    scalars = {p.name: values.get(p.name) or {} for p in params if not p.array}
    arrays = [(p, {"parameter_name": p.name, "shape_spec": array_shape(p)}) for p in params if p.array]
    return arrays, values, scalars


def _no_rule_warning(op, p, prm, rule, scalars):
    # the case table's values are not read here: a library operator with one is taken to have them
    has_range = bool(p.choices) or (p.min is not None and p.max is not None)
    return _value_rules().no_rule_warning(prm, rule, scalars, f"{op.name} {p.name}",
                                          has_sdk_values=op.sdk_cases is not None, has_range=has_range,
                                          derived=op_derived(op))


def warning_problems(op: CustomOperator) -> List[tuple]:
    """Non-blocking warnings as (message, field): an array parameter without a value rule whose shape
    varies per chain (value_rules.no_rule_warning)."""
    arrays, values, scalars = _array_rule_inputs(op)
    out = []
    for p, prm in arrays:
        warning = _no_rule_warning(op, p, prm, values.get(p.name) or {}, scalars)
        if warning:
            out.append((f"Signal chain tests: {warning}", "signal_chain.ranges"))
    return out


def rule_starters(op: CustomOperator) -> dict:
    """parameter -> a starter value rule, for the parameters that need one: a shape axis defined from the
    parameter's own size (dims_needed, an error without a rule), or a per-chain shape the SDK case values
    cannot fill (no_rule_warning). The starter holds the dims to try (every channel; add 1 for a shared row); a 2-D array also gets
    generator operator_specific with the function left empty, to be completed. Every other parameter needs none."""
    arrays, values, scalars = _array_rule_inputs(op)
    derived = op_derived(op)
    out = {}
    for p, prm in arrays:
        axes = _value_rules().dims_needed(prm, derived)
        two_d = len(_array_axes(p)) >= 2
        if not axes and not _no_rule_warning(op, p, prm, {}, scalars):
            continue
        rule = {"generator": "operator_specific", "function": ""} if two_d else {"generator": "sdk_cases"}
        if axes:
            rule["dims"] = {a: {"choices": ["num_channels"]} for a in axes}
        out[p.name] = rule
    return out


def _dims_needed(op) -> dict:
    """parameter -> the shape axes defined from its own size (the parameter's value rule needs a dims
    entry for each), for the array parameters of the operator (value_rules.dims_needed)."""
    needed = {}
    for p in op.build_time_params + op.runtime_params:
        if not p.array:
            continue
        axes = _value_rules().dims_needed({"parameter_name": p.name, "shape_spec": array_shape(p)},
                                          op_derived(op))
        if axes:
            needed[p.name] = axes
    return needed


def _scalar_names(op):
    """(scalar parameter names, all parameter names) of the operator, with the names the tool generates: the
    stream counts, a variadic output's per-stream list (split's out_channels_list) and is_interleaved."""
    _, var_out = variadic_sides(op)
    generated = _count_names(op) | {"is_interleaved"}
    scalars = {p.name for p in op.build_time_params + op.runtime_params if not p.array} | generated
    names = {p.name for p in op.build_time_params + op.runtime_params} | generated
    if var_out and op.outputs[0].split_axis in VARIADIC_LISTS:
        names.add(VARIADIC_LISTS[op.outputs[0].split_axis])
    return scalars, names


def _check_tolerance(op, err):
    """Problems with the Operator Spec's tolerance (test.tolerance), reported on its fields."""
    tl = op.tolerance
    if not isinstance(tl, dict):
        err("Signal chain tests: expected a tolerance object with lsb / scale_param", "tolerance")
        return
    unknown = sorted(set(tl) - set(TOLERANCE_DEFAULTS))
    if unknown:
        err(f"Signal chain tests: unknown tolerance field(s) {', '.join(unknown)}; expected "
            f"{', '.join(TOLERANCE_DEFAULTS)}", "tolerance")
    tol = tl.get("lsb", 0)
    if not is_number(tol) or tol < 0:
        err("Signal chain tests: tolerance (LSB) must be a number, 0 or more", "tolerance.lsb")
    scalars, _ = _scalar_names(op)
    scale = tl.get("scale_param")
    if scale is not None and scale not in scalars:
        err(f"Signal chain tests: tolerance scale parameter '{scale}' must be a scalar parameter of the "
            "operator (e.g. numStages)", "tolerance.scale_param")


def _signal_chain_fields() -> dict:
    """test.signal_chain's fields as the operator schema declares them (type, spectrum_role, conversions, ranges,
    stateful, dru_offloaded, internal, max_channels, input_range), so a field added to the schema needs no change here."""
    try:
        schema = json.loads(SCHEMA_PATH.read_text())
        return schema["properties"]["test"]["properties"]["signal_chain"]["properties"]
    except (OSError, KeyError, ValueError):
        return {k: {} for k in SIGNAL_CHAIN_ORDER}


_JSON_TYPES = {"boolean": bool, "string": str, "object": dict, "number": (int, float), "integer": int}


def _schema_value_problem(value, prop: dict) -> Optional[str]:
    """Why `value` does not fit the schema property `prop` (its type, enum, oneOf and object keys), or None."""
    if "oneOf" in prop:                          # fits if any alternative fits
        problems = [_schema_value_problem(value, alt) for alt in prop["oneOf"]]
        return None if None in problems else " or ".join(problems)
    kind = _JSON_TYPES.get(prop.get("type"))
    if kind and (not isinstance(value, kind) or (prop["type"] != "boolean" and isinstance(value, bool))):
        return f"expected a {prop['type']}"
    if "enum" in prop and value not in prop["enum"]:
        return f"expected one of {', '.join(map(str, prop['enum']))}"
    if isinstance(value, dict) and prop.get("additionalProperties") is False:
        inner = prop.get("properties", {})
        extra = sorted(set(value) - set(inner))
        if extra:
            return f"unknown key(s) {', '.join(extra)}"
        for k, v in value.items():
            problem = _schema_value_problem(v, inner[k])
            if problem:
                return f"{k}: {problem}"
    return None


def _check_signal_chain(op, err):
    """Problems with the Operator Spec's signal_chain (test.signal_chain), reported on its fields: checked against the
    operator schema's test.signal_chain (field names, types, enums), then the fields that belong to one type only."""
    sc = op.signal_chain
    if not isinstance(sc, dict):
        err("Signal chain tests: expected an object with type and ranges", "signal_chain")
        return
    fields = _signal_chain_fields()
    legacy = {"values": "ranges", "converter": "category", "spectrum": "category / spectrum_role", "type": "category"}
    unknown = sorted(set(sc) - set(fields))
    if unknown:
        hint = "".join(f"; {k} is now {legacy[k]}" for k in unknown if k in legacy)
        err(f"Signal chain tests: unknown field(s) {', '.join(unknown)}; expected {', '.join(fields)}{hint}", "signal_chain")
    for name in sorted(set(sc) & set(fields)):
        val = sc[name]
        if name == "ranges" or val is None or val == "":
            continue
        if name in ("internal", "conversions", "input_range") and not val:
            continue
        if name == "max_channels":
            if not isinstance(val, int) or isinstance(val, bool) or val < 1:
                err("Signal chain tests: max_channels must be a whole number, 1 or more", "signal_chain.max_channels")
            continue
        problem = _schema_value_problem(val, fields[name])
        if problem:
            err(f"Signal chain tests: {name}: {problem}", f"signal_chain.{name}")
    kind = sc.get("category") or "standard"
    if sc.get("conversions") and kind != "dtype_converter":
        err("Signal chain tests: conversions apply only to category dtype_converter; set Category to dtype_converter or "
            "clear them", "signal_chain.conversions")
    elif isinstance(sc.get("conversions"), dict):
        supported = list(op.inputs[0].dtypes) if op.inputs else []
        for src, outs in sc["conversions"].items():
            for dst in (outs if isinstance(outs, list) else []):
                if src == dst:
                    err(f"Signal chain tests: conversion {src} -> {dst}: a dtype does not convert to itself",
                        "signal_chain.conversions")
                for dt in dict.fromkeys((src, dst)):
                    if dt not in supported:
                        err(f"Signal chain tests: conversion {src} -> {dst}: {dt} is not one of the input's data types "
                            f"({', '.join(supported)})", "signal_chain.conversions")
    if sc.get("spectrum_role") and kind != "spectrum":
        err("Signal chain tests: spectrum_role applies only to category spectrum; set Category to spectrum or clear it",
            "signal_chain.spectrum_role")
    if kind == "spectrum" and not sc.get("spectrum_role"):
        err("Signal chain tests: category spectrum needs a spectrum_role (enter, exit or process)", "signal_chain.spectrum_role")
    _, names = _scalar_names(op)
    values = sc.get("ranges", {})
    if not isinstance(values, dict):
        err("Signal chain tests: ranges must be parameter: rule pairs", "signal_chain.ranges")
        values = {}
    for name, rule in values.items():
        if name not in names:
            err(f"Signal chain tests: range for '{name}', which is not a parameter of the operator",
                "signal_chain.ranges")
        if not isinstance(rule, dict) or not isinstance(rule.get("generator"), str) \
                or not re.match(r"^[a-z][a-z0-9_]*$", rule["generator"]):
            err(f"Signal chain tests: the range for '{name}' needs a generator, e.g. "
                '{"generator": "range", "min": 0.5, "max": 2.0}', "signal_chain.ranges")
            continue
        problem = _value_rule_problem(rule)
        if problem:
            err(f"Signal chain tests: '{name}': {problem}", "signal_chain.ranges")
    for name, axes in _dims_needed(op).items():
        rule = values.get(name)
        given = (rule.get("dims") if isinstance(rule, dict) else None) or {}
        case_config = (op.sdk_cases or {}).get("config") if isinstance(op.sdk_cases, dict) else None
        # An axis the SDK case table sets (panning's num_channels = len(_layout)) needs no rule of its own
        missing = [a for a in axes if a not in given and a not in (case_config or {})]
        if missing:
            err(f"Signal chain tests: '{name}': the shape needs {', '.join(missing)} (defined from {name}'s own "
                f"size); add a dims rule, e.g. {{\"dims\": {{\"{missing[0]}\": {{\"choices\": [\"num_channels\"]}}}}}}", "signal_chain.ranges")


PYEVAL_FIELDS = ("model", "args")
SDK_CASES_FIELDS = ("csv", "where", "import", "config")
_MODULE = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*$")
_MODEL = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)+$")
_NAME = re.compile(r"^[A-Za-z_][A-Za-z0-9_]*$")


def _lines(value):
    """A one-or-more-lines field (a string, or a list of strings) as a list."""
    return [value] if isinstance(value, str) else list(value or [])


def _check_import(value, err, label, field):
    """An import field, the same for tvm.pyeval and test.sdk_cases: dotted module names."""
    for m in _lines(value):
        if not isinstance(m, str) or not _MODULE.match(m.strip()):
            err(f"{label}: import '{m}' must be a dotted module name, e.g. DSPLIB.TISP_fir.fir", field)


def _check_pyeval(pe, err):
    """Problems with the Operator Spec's pyeval, reported on its fields."""
    if not isinstance(pe, dict):
        err("Pyeval reference: expected an object with model and args", "pyeval")
        return
    unknown = sorted(set(pe) - set(PYEVAL_FIELDS))
    if unknown:
        err(f"Pyeval reference: unknown field(s) {', '.join(unknown)}; expected {', '.join(PYEVAL_FIELDS)}", "pyeval")
    model = pe.get("model")
    if not isinstance(model, str) or not model.strip():
        err("Pyeval reference: name the model class, e.g. AUDIOLIB.TISP_myKernel.myKernel.MyKernel", "pyeval.model")
    elif not _MODEL.match(model.strip()):
        err(f"Pyeval reference: model '{model}' must be the model class's dotted path, e.g. "
            "DSPLIB.TISP_fir.fir.FIR", "pyeval.model")
    args = pe.get("args")
    if args is not None and not isinstance(args, dict):
        err("Pyeval reference: args must be name: expression pairs", "pyeval.args")
        return
    for name, expr in (args or {}).items():
        if not _NAME.match(str(name).strip()):
            err(f"Pyeval reference: args name '{name}' must be a Python name", "pyeval.args")
        if not isinstance(expr, str) or not expr.strip():
            err(f"Pyeval reference: args '{name}' needs an expression", "pyeval.args")
            continue
        try:
            ast.parse(expr.strip(), mode="eval")
        except SyntaxError as e:
            err(f"Pyeval reference: args '{name}': '{expr}' is not an expression: {e.msg}", "pyeval.args")


def _check_axes(op, err):
    """The operator-level shape_helpers: a formula per computed axis, a list of expressions per allowed axis."""
    axes = op.shape_helpers
    if not isinstance(axes, dict) or not axes or set(axes) - {"computed", "allowed"}:
        err("Shape helpers: give computed and / or allowed axes as 'name: value; name: value'", "shape_helpers")
        return
    derived, allowed = axes.get("computed"), axes.get("allowed")
    if derived is not None:
        if not isinstance(derived, dict) or not derived:
            err("Computed axes: write 'name: formula; name: formula'", "shape_helpers.computed")
            derived = {}
        for k, f in derived.items():
            if not (isinstance(k, str) and IDENTIFIER.match(k)) or not isinstance(f, str) or not f.strip():
                err(f"Computed axes: '{k}' needs a name and a formula", "shape_helpers.computed")
                continue
            try:
                tree = ast.parse(str(friendly_formula(f)), mode="eval")
            except SyntaxError:
                err(f"Computed axes: '{k}' formula '{f}' is not a valid expression", "shape_helpers.computed")
                continue
            bad = next((n.func.id if isinstance(n.func, ast.Name) else "?" for n in ast.walk(tree)
                        if isinstance(n, ast.Call) and not (isinstance(n.func, ast.Name) and n.func.id in FORMULA_FUNCS)), None)
            if bad:
                err(f"Computed axes: '{k}' calls {bad}(); only max, min, sum, align_up and pow2_ceil are known", "shape_helpers.computed")
            # An axis an array also derives (e.g. a matrix's column count given here as sum(num_channels)
            # instead of max(1, <array>_size // <rows>)) takes the formula given here (op_derived);
            # tisp checks the array's real extent against it.
    if allowed is not None:
        if not (isinstance(allowed, dict) and allowed and all(
                isinstance(k, str) and IDENTIFIER.match(k) and isinstance(v, list) and v
                and all(isinstance(e, str) and e.strip() for e in v) for k, v in allowed.items())):
            err("Allowed axes: write 'name: expr | expr; name: expr'", "shape_helpers.allowed")
        else:
            for k, v in allowed.items():
                for e in v:
                    if parse_formula(e) is None:
                        err(f"Allowed axes: '{e}' ({k}) does not parse", "shape_helpers.allowed")


def _check_sdk_cases(sc, err):
    """Problems with the Operator Spec's sdk_cases, reported on its fields."""
    if not isinstance(sc, dict):
        err("SDK cases: expected an object with csv / where / import / config", "sdk_cases")
        return
    unknown = sorted(set(sc) - set(SDK_CASES_FIELDS))
    if unknown:
        err(f"SDK cases: unknown field(s) {', '.join(unknown)}; expected {', '.join(SDK_CASES_FIELDS)}", "sdk_cases")
    if not isinstance(sc.get("csv"), str) or not sc["csv"].strip():
        err("SDK cases: csv is required, e.g. test/TISP_idat_gen/AUDIOLIB/TISP_gainNCh/test_cases_list.csv",
            "sdk_cases.csv")
    where = sc.get("where")
    if isinstance(where, str) and where.strip():
        try:
            ast.parse(where.strip(), mode="eval")
        except SyntaxError as e:
            err(f"SDK cases: where '{where}' is not an expression: {e.msg}", "sdk_cases.where")
    _check_import(sc.get("import"), err, "SDK cases", "sdk_cases.import")
    config = sc.get("config")
    if not isinstance(config, dict) or not config:
        err("SDK cases: config needs at least case_id, e.g. case_id: ID", "sdk_cases.config")
    else:
        if "case_id" not in config:
            err("SDK cases: config needs case_id, the row's case ID, e.g. case_id: ID", "sdk_cases.config")
        for name, value in config.items():
            if not IDENTIFIER.match(str(name)):
                err(f"SDK cases: config name '{name}' must be an axis or parameter name", "sdk_cases.config")
            if isinstance(value, str):
                try:
                    ast.parse(value.strip(), mode="eval")
                except SyntaxError as e:
                    err(f"SDK cases: config '{name}: {value}' is not an expression: {e.msg}", "sdk_cases.config")
            elif not is_number(value) and not isinstance(value, (bool, list)):
                err(f"SDK cases: config '{name}' must be an expression or a number", "sdk_cases.config")


def out_dtype_of(op, port):
    """The master JSON dtype of output port: input0's (relation), a fixed dtype, a map from the input's, or its
    parameter's. Left unset, the parameter is its default; unspecified_dtype lists only the input dtypes whose
    unset output differs from it (given ones, or a default the input's allowed_dtypes exclude: the first they allow)."""
    if port.dtype_relation == "fixed":
        return {"mode": "fixed", "specifier": port.dtype_fixed}
    if port.dtype_relation == "map":
        return {"mode": "map", "specifier": "input_dtype", "dtype_map": dict(port.dtype_map)}
    if port.dtype_relation != "parameter":
        return {"mode": "relation", "specifier": "same",
                **({"index": port.dtype_input} if valid_dtype_input(op, port) else {})}
    out = {"mode": "parameter", "specifier": port.dtype_parameter}
    if port.dtype_allowed:
        out["allowed_dtypes"] = {k: list(v) for k, v in port.dtype_allowed.items()}
    # Only the exceptions: an unset parameter already falls back to its default (resolve_output_dtype)
    default = out_dtype_default(port)
    if getattr(port, "unspecified_dtype", None) is not None:
        unset = dict(port.unspecified_dtype)
    else:   # a default the input's allowed_dtypes exclude is the first dtype they allow
        allowed = port.dtype_allowed or {}
        unset = {dt: (default if default in allowed.get(dt, [default]) else allowed[dt][0])
                 for dt in (op.inputs[0].dtypes if op.inputs else [])}
    unset = {dt: v for dt, v in unset.items() if v != default}
    if unset:
        out["unspecified_dtype"] = unset
    return out


def op_derived(op):
    """The operator's shape_helpers.computed: each array's own axis formula (own_axis_formula), then the formulas
    the operator carries in `shape_helpers`."""
    out = {}
    for p in op.build_time_params + op.runtime_params:
        if p.array:
            out.update(own_axis_formula(p, op) or {})
    out.update((op.shape_helpers or {}).get("computed") or {})
    return out


def auto_axes(op):
    """The axes the tool derives on its own, for the form's read-only rows: [{name, formula, source}], one per
    array with exactly one own axis (the array that derives it is the source)."""
    out = []
    for p in op.build_time_params + op.runtime_params:
        if p.array:
            for name, formula in (own_axis_formula(p, op) or {}).items():
                out.append({"name": name, "formula": formula, "source": p.name})
    return out


def op_allowed(op):
    """The operator's shape_helpers.allowed: the lists the operator carries in `shape_helpers`."""
    return {k: list(v) for k, v in ((op.shape_helpers or {}).get("allowed") or {}).items()}


def own_axis_formula(p, op):
    """The derived axis of array p: its one own axis as its element count over its other axes
    ("max(1, coeffs_size // num_taps)"), so tisp reads it whatever shape the array arrives in
    (a flattened CSV row included). None without exactly one own axis."""
    own = [a for a, q in _own_axes(op) if q == p.name]
    if len(own) != 1:
        return None
    others = [a for a in _array_axes(p) if a != own[0]]
    if not others:
        return {own[0]: f"{p.name}_size"}
    product = array_count(Parameter(name=p.name, type=p.type, array=True, size=", ".join(str(a) for a in others)))
    divisor = unparse_formula(_tree(ast.parse(str(product), mode="eval")))
    if len(others) > 1 or not IDENTIFIER.match(str(others[0])):
        divisor = f"({divisor})"
    return {own[0]: f"max(1, {p.name}_size // {divisor})"}


def node_shape(op):
    """The node's GUI shape: a fan-in draws as a multiplexer (as concat), a fan-out as a
    demultiplexer (as split), anything else as a square."""
    if getattr(op.gui, "shape_widget", ""):
        return op.gui.shape_widget
    var_in, var_out = variadic_sides(op)
    if var_in or (len(op.inputs) > 1 and len(op.outputs) == 1):
        return "multiplexer"
    if var_out or (len(op.inputs) == 1 and len(op.outputs) > 1):
        return "demultiplexer"
    return "square"


def _is_circular(state):
    return state.circular not in (None, False, "")


def circular_trees(size):
    """(size, alignment) trees of a circular buffer of plain size (a tree): each row of rows *
    row_length * dtype_size (a size in another form is one row) becomes a C7x streaming-engine
    circular block, a power of two of at least the SoC's smallest (2^(CBK + 9) bytes), and the
    buffer is aligned to it."""
    factors, n = [], size
    while n["t"] == "bin" and n["op"] == "Mult":
        factors.insert(0, n["right"])
        n = n["left"]
    factors.insert(0, n)
    mult = lambda a, b: {"t": "bin", "op": "Mult", "left": a, "right": b}
    name = lambda i: {"t": "name", "id": i}
    rows, row = [], size
    if len(factors) >= 2 and factors[-1] == name("dtype_size"):
        rows, row = factors[:-2], mult(factors[-2], factors[-1])
    block = {"t": "call", "func": name("max"),
             "args": [name("soc_circular_alignment"), {"t": "call", "func": name("pow2_ceil"), "args": [row]}]}
    circ = block
    if rows:
        height = rows[0]
        for f in rows[1:]:
            height = mult(height, f)
        circ = mult(height, block)
    return circ, block


def circular_formulas(size):
    """(size, alignment) of a circular buffer of plain size (rows * row_length * dtype_size):
        rows * max(soc_circular_alignment, pow2_ceil(row_length * dtype_size)),
        max(soc_circular_alignment, pow2_ceil(row_length * dtype_size));
    None for a size that does not parse."""
    try:
        circ, block = circular_trees(_tree(ast.parse(str(size), mode="eval")))
    except SyntaxError:
        return None
    return unparse_formula(circ), unparse_formula(block)


def state_formulas(state):
    """(size, alignment) formulas of a state. An always-circular state's are its circular ones
    (circular_size / circular_alignment, by default circular_formulas(size)); one circular under a
    condition (circular "mode == 1") has "<circular> if mode == 1 else <plain>", the plain alignment
    its own (soc_alignment by default)."""
    if not _is_circular(state) or state.size in (None, ""):
        return state.size, state.alignment
    plain_align = str(state.alignment if state.alignment is not None else "").strip() or "soc_alignment"
    try:
        size = _tree(ast.parse(str(state.size), mode="eval"))
        test = None if state.circular is True else _tree(ast.parse(str(state.circular), mode="eval"))
        align = _tree(ast.parse(plain_align, mode="eval"))
        circ, block = circular_trees(size)
        if state.circular_size not in (None, ""):
            circ = _tree(ast.parse(str(state.circular_size), mode="eval"))
        if state.circular_alignment not in (None, ""):
            block = _tree(ast.parse(str(state.circular_alignment), mode="eval"))
    except SyntaxError:
        return state.size, state.alignment  # the formula checks report it
    if test is None:
        return unparse_formula(circ), unparse_formula(block)
    return (unparse_formula({"t": "ifexp", "test": test, "body": circ, "orelse": size}),
            unparse_formula({"t": "ifexp", "test": test, "body": block, "orelse": align}))


def parse_formula(text):
    """The formula tree of text, None when it does not parse."""
    try:
        return _tree(ast.parse(str(text), mode="eval"))
    except (SyntaxError, ValueError):
        return None


def tisp_class_full(op) -> str:
    """The generated node's class, TISP::<NS>::<Class> (tisp_kernel_generator naming)."""
    _, cls = tisp_names(op.name)
    return f"TISP::{LIBRARY_INFO[op.library]['ns']}::{cls}"


# Nested intake objects and the dataclass each is read into.
_NESTED = {"inputs": InputPort, "outputs": OutputPort, "states": State,
           "build_time_params": Parameter, "runtime_params": Parameter,
           "gui": NodeGui, "code": Code, "library_generation": LibraryGeneration}

_CODE_FIELDS = ("includes", "construction_code", "execute_code", "apply_params_code")


def _rename_config(text):
    """Code written for the node's former BuildParams names, in TISP's: <Node>Config, pConfig, _config."""
    text = re.sub(r"\bpBuildParams\b", "pConfig", text)
    text = re.sub(r"\b_buildParams\b", "_config", text)
    return re.sub(r"\b(\w*)BuildParams\b", r"\1Config", text)


def _move_param_allowed(data):
    """Move each parameter's old `allowed` ({axis: [expressions]}) into the operator's shape_helpers.allowed."""
    moved, lists = {}, {}
    for key in ("build_time_params", "runtime_params"):
        rows = data.get(key)
        if not isinstance(rows, list) or not any(isinstance(r, dict) and "allowed" in r for r in rows):
            continue
        lists[key] = []
        for r in rows:
            if isinstance(r, dict) and "allowed" in r:
                r = dict(r)
                old = r.pop("allowed")
                if isinstance(old, dict):
                    moved.update(old)
            lists[key].append(r)
    if not lists:
        return data
    out = {**data, **lists}
    allowed = {**moved, **((data.get("shape_helpers") or {}).get("allowed") or {})}
    if allowed:
        out["shape_helpers"] = {**(data.get("shape_helpers") or {}), "allowed": allowed}
    return out


def upgrade_intake(data):
    """An Operator Spec of an older tool, in the current fields:
      - its code.global_definition (removed; the .cpp wrote it straight after the includes) joins the end of
        code.includes, the default includes when those were empty;
      - its code names the node's construction struct as TISP does: <Node>Config, pConfig, _config (it was
        <Node>BuildParams, pBuildParams, _buildParams);
      - its library_generation.header_path (str) is normalised to header_paths (list);
      - an array parameter's own `allowed` (removed; the master JSON keeps every axis in `shape_helpers`) moves into
        shape_helpers.allowed (an entry already there wins)."""
    data = _move_param_allowed(data)
    libgen = data.get("library_generation")
    if isinstance(libgen, dict) and ("header_path" in libgen or "header_paths" not in libgen):
        new_libgen = dict(libgen)
        hp = new_libgen.pop("header_path", None)
        if "header_paths" not in new_libgen:
            if isinstance(hp, list):
                new_libgen["header_paths"] = hp
            elif isinstance(hp, str) and hp.strip():
                new_libgen["header_paths"] = [p.strip() for p in hp.split() if p.strip()]
            else:
                new_libgen["header_paths"] = []
        data = {**data, "library_generation": new_libgen}
    code = data.get("code")
    if not isinstance(code, dict):
        return data
    new = dict(code)
    if "global_definition" in new:
        extra = str(new.pop("global_definition") or "").strip("\n")
        if extra.strip():
            head = str(new.get("includes") or "")
            if not head.strip():         # the generator's default: the node's library and the code's (validate)
                library = str(data.get("library") or "audiolib").lower()
                uses = {str(u).lower() for u in new.get("uses") or []} | ({library} if library_rule(library, "uses_own_library") else set())
                head = default_includes(tisp_names(str(data.get("name") or ""))[0], library,
                                             [u for u in XLIBS if u in uses])
            new["includes"] = head.rstrip("\n") + "\n\n" + extra + "\n"
    for k in _CODE_FIELDS:
        if isinstance(new.get(k), str):
            new[k] = _rename_config(new[k])
    return data if new == code else {**data, "code": new}


_IN_TYPE_FIELDS = ("dtypes", "dtype_source")
_OUT_TYPE_FIELDS = ("dtype_relation", "dtype_fixed", "dtype_map", "dtype_allowed", "dtype_parameter", "dtype_choices",
                    "dtype_default", "dtype_description", "dtype_display_name", "unspecified_dtype", "dtype_source",
                    "dtype_input")
# The from_param keys of an output's `dtype` and the output field each sets
_PARAM_DTYPE_KEYS = {"choices": "dtype_choices", "default": "dtype_default", "allowed": "dtype_allowed",
                     "unspecified": "unspecified_dtype", "description": "dtype_description",
                     "display_name": "dtype_display_name"}
_SAME_AS = re.compile(r"in(\d+)\Z")


def _translate_port_dtypes(data):
    """Rewrite the `dtype` shorthand of each input and output port of an intake dict into the per-port type fields
    it stands for, and drop it, so everything after the loader sees the older form. An input: "int32" (dtypes
    [int32], dtype_source fixed), a list (dtypes) or {"same_as": "in<j>"} (dtype_source same:<j>, dtypes of input j).
    An output: "int32" (relation fixed), {"same_as": "in<k>"} (relation same, dtype_input k), {"from_param": name, ...}
    (relation parameter) or {"map": {...}} (relation map). Returns data itself when no port uses it."""
    ports = {side: data.get(side) for side in ("inputs", "outputs")}
    if not any(isinstance(p, dict) and "dtype" in p for lst in ports.values() if isinstance(lst, list) for p in lst):
        return data
    errors = []
    new = dict(data)
    tmpl = data.get("template_input", 0)
    for side, lst in ports.items():
        if not isinstance(lst, list):
            continue
        new[side] = [dict(p) if isinstance(p, dict) else p for p in lst]
    n_in = len(new["inputs"]) if isinstance(new.get("inputs"), list) else 0

    def known(t, where):
        if not isinstance(t, str) or t not in PORT_DTYPES:
            errors.append(f"{where}: data type {t!r} must be one of {', '.join(PORT_DTYPES)}")
            return False
        return True

    def same_as(spec, where, i, is_input):
        ref = spec.get("same_as")
        m = _SAME_AS.match(ref) if isinstance(ref, str) else None
        if not m:
            errors.append(f"{where}: same_as must be 'in<j>', the input it follows (got {ref!r})")
            return None
        j = int(m.group(1))
        if not j < n_in:
            errors.append(f"{where}: same_as {ref!r} names no input (the operator has {n_in})")
        elif is_input and j == i:
            errors.append(f"{where}: an input cannot be the same as itself")
        else:
            return j
        return None

    pending = []        # (input index, j): same_as inputs, resolved once the others are translated
    for side, is_input in (("inputs", True), ("outputs", False)):
        for i, port in enumerate(new.get(side) or []):
            if not isinstance(port, dict) or "dtype" not in port:
                continue
            spec = port.pop("dtype")
            where = f"{side}[{i}].dtype"
            old = [k for k in (_IN_TYPE_FIELDS if is_input else _OUT_TYPE_FIELDS) if k in port]
            if old:
                errors.append(f"{where}: cannot be combined with {', '.join(old)}; write the type one way")
                continue
            if isinstance(spec, str):
                if known(spec, where):
                    port.update({"dtypes": [spec], "dtype_source": "fixed"} if is_input
                                else {"dtype_relation": "fixed", "dtype_fixed": spec})
            elif isinstance(spec, list):
                if not is_input:
                    errors.append(f"{where}: an output has no list of data types; use a type, same_as, from_param or map")
                elif not spec:
                    errors.append(f"{where}: select at least one data type")
                elif all([known(t, where) for t in spec]):
                    port["dtypes"] = list(spec)
            elif isinstance(spec, dict):
                allowed = {"same_as"} if is_input else {"same_as", "from_param", "map", *_PARAM_DTYPE_KEYS}
                unknown = sorted(set(spec) - allowed)
                if unknown:
                    errors.append(f"{where}: unknown key(s) {', '.join(unknown)}; expected {', '.join(sorted(allowed))}")
                elif "same_as" in spec:
                    if len(spec) > 1:
                        errors.append(f"{where}: same_as stands alone")
                        continue
                    j = same_as(spec, where, i, is_input)
                    if j is None:
                        continue
                    if is_input:
                        port["dtype_source"] = f"same:{j}"
                        pending.append((i, j))
                    else:
                        port["dtype_relation"] = "same"
                        if j != tmpl:       # the template input's type is what relation same means without an index
                            port["dtype_input"] = j
                elif "from_param" in spec:
                    if "map" in spec or not isinstance(spec["from_param"], str) or not spec["from_param"]:
                        errors.append(f"{where}: from_param is the parameter's name, alone with its options")
                        continue
                    port["dtype_relation"] = "parameter"
                    port["dtype_parameter"] = spec["from_param"]
                    port.update({_PARAM_DTYPE_KEYS[k]: v for k, v in spec.items() if k in _PARAM_DTYPE_KEYS})
                elif "map" in spec:
                    if not isinstance(spec["map"], dict) or not spec["map"] or set(spec) - {"map"}:
                        errors.append(f"{where}: map is a non-empty {{input type: output type}} object, alone")
                        continue
                    port["dtype_relation"] = "map"
                    port["dtype_map"] = spec["map"]
                else:
                    errors.append(f"{where}: expected same_as, from_param or map")
            else:
                errors.append(f"{where}: expected a data type, a list of them or an object, got {type(spec).__name__}")
    for i, j in pending:
        ref = new["inputs"][j]
        if isinstance(ref, dict) and "dtypes" in ref:
            new["inputs"][i]["dtypes"] = list(ref["dtypes"])    # a same:<j> input has input j's data types
    if errors:
        raise IntakeError(errors)
    return new


def from_dict(cls, data, where):
    """Build dataclass cls from an intake dict, naming the key when one is wrong."""
    if not isinstance(data, dict):
        raise IntakeError([f"{where}: expected an object, got {type(data).__name__}"])
    if cls is CustomOperator:
        data = _translate_port_dtypes(upgrade_intake(data))
        group = LIBRARY_GUI_GROUPS.get(data.get("library"))     # a library that fixes the category: its default
        gui = data.get("gui")
        if group and (gui is None or (isinstance(gui, dict) and "group" not in gui)):
            data = {**data, "gui": {**(gui or {}), "group": group}}
    fields = {f.name for f in dataclasses.fields(cls) if f.init}
    unknown = sorted(set(data) - fields)
    if unknown:
        raise IntakeError([f"{where}: unknown field(s) {', '.join(unknown)}; "
                           f"expected {', '.join(sorted(fields))}"])
    values = {}
    for key, value in data.items():
        nested = _NESTED.get(key) if cls is CustomOperator else None
        if nested is None or value is None:
            values[key] = value
        elif isinstance(value, list):
            values[key] = [from_dict(nested, v, f"{key}[{i}]") for i, v in enumerate(value)]
        else:
            values[key] = from_dict(nested, value, key)
    try:
        return cls(**values)
    except TypeError as e:          # a required field is missing
        raise IntakeError([f"{where}: {e}"]) from None


def load_intake(path) -> CustomOperator:
    """Read an intake JSON file into a CustomOperator."""
    path = pathlib.Path(path)
    try:
        data = json.loads(path.read_text())
    except (OSError, json.JSONDecodeError) as e:
        raise IntakeError([f"cannot read {path}: {e}"]) from None
    return from_dict(CustomOperator, data, path.name)


CUSTOM_LIBRARY = "custom"


def norm_lib_list(val):
    """Normalise a lib_files value (str or list[str]) to a list of stripped non-empty paths."""
    if val is None:
        return []
    paths = val if isinstance(val, list) else [val]
    return [p.strip() for p in paths if isinstance(p, str) and p.strip()]


def default_icon(op):
    """The node's icon when the Operator Spec names none: a custom node shows the generic image."""
    return library_rule(op.library, "default_icon")


def library_generation_of(op):
    """The build settings of the node's makefile: a custom node always has one (its own module makefile)."""
    if op.library_generation is None and library_rule(op.library, "own_makefile"):
        return LibraryGeneration()
    return op.library_generation


def _plain_state_size(rows, cols):
    """A state's size from the form's Height (rows) and Width (row length): rows * row_length * dtype_size."""
    def wrap(expr):
        e = str(expr).strip()
        if not e:
            return "1"
        return e if re.fullmatch(r"[A-Za-z_]\w*", e) or (e.startswith("(") and e.endswith(")")) else f"({e})"
    r = str(rows if rows is not None else "").strip() or "1"
    c = str(cols if cols is not None else "").strip() or "num_samples"
    return f"{wrap(c)} * dtype_size" if r == "1" else f"{wrap(r)} * {wrap(c)} * dtype_size"


def state_rows_cols(size):
    """[rows, row length] of a state's size formula, as the form's Height and Width; None when it does not parse.
    A conditional size reads its plain branch; a circular row, max(soc_circular_alignment, pow2_ceil(x *
    dtype_size)), holds x elements."""
    tree = parse_formula(size) if size is not None else None
    if not tree:
        return None
    base = tree["orelse"] if tree["t"] == "ifexp" else tree
    factors, n = [], base
    while n["t"] == "bin" and n["op"] == "Mult":
        factors.insert(0, n["right"])
        n = n["left"]
    factors.insert(0, n)
    last = factors[-1]

    def is_name(t, name):
        return t["t"] == "name" and t["id"] == name

    def circular_row(t):
        if (t["t"] == "call" and is_name(t["func"], "max") and len(t["args"]) == 2
                and is_name(t["args"][0], "soc_circular_alignment") and t["args"][1]["t"] == "call"
                and is_name(t["args"][1]["func"], "pow2_ceil") and len(t["args"][1]["args"]) == 1):
            inner = t["args"][1]["args"][0]
            if inner["t"] == "bin" and inner["op"] == "Mult" and is_name(inner["right"], "dtype_size"):
                return inner["left"]
        return None

    rows, cols = [], base
    if circular_row(last):
        rows, cols = factors[:-1], circular_row(last)
    elif len(factors) >= 2 and is_name(last, "dtype_size"):
        rows, cols = factors[:-2], factors[-2]
    height = None
    for f in rows:
        height = f if height is None else {"t": "bin", "op": "Mult", "left": height, "right": f}
    return [unparse_formula(height) if height else "1", unparse_formula(cols)]


# The values the form shows for a spec but does not write (the front end serves them; it holds no spec logic itself)

def _same_text(a, b):
    """Whether two formulas read the same once each is written out the same way."""
    def norm(f):
        text = str(f if f is not None else "").strip()
        t = parse_formula(text)
        return unparse_formula(t) if t else text
    return norm(a) == norm(b)


def form_state(st):
    """The form's fields for an Operator Spec state: its Height and Width and circular choice when they give its
    formulas back exactly, else Custom formulas with its size and alignment as written."""
    fields = {f.name for f in dataclasses.fields(State)}
    size, align = state_formulas(State(**{k: v for k, v in st.items() if k in fields}))
    size_text = str(size if size is not None else "").strip()
    align_text = str(align if align is not None else "").strip() or "soc_alignment"
    rows, cols = state_rows_cols(size_text) or ["1", "num_samples"]
    tree = parse_formula(size_text)
    when = unparse_formula(tree["test"]) if tree and tree["t"] == "ifexp" else "mode == 1"
    base = {"name": str(st.get("name") or "").strip(), "description": str(st.get("description") or ""),
            "rows": rows, "cols": cols, "circular_when": when, "clear_on_reset": st.get("clear_on_reset") is not False,
            **({"residence": st["residence"]} if st.get("residence") else {})}
    plain = _plain_state_size(rows, cols)
    circ = circular_formulas(plain)
    candidates = [(False, False, plain, "soc_alignment")]
    if circ:
        circ_div = (circ[0].replace(circ[1], f"({circ[1]} // dtype_size) * dtype_size"), circ[1])
        candidates += [(True, True, circ[0], circ[1]),
                       (True, False, f"{circ[0]} if {when} else {plain}", f"{circ[1]} if {when} else soc_alignment"),
                       (True, True, circ_div[0], circ_div[1]),
                       (True, False, f"{circ_div[0]} if {when} else {plain}", f"{circ_div[1]} if {when} else soc_alignment")]
    for circular, always, cand_size, cand_align in candidates:
        if _same_text(cand_size, size_text) and _same_text(cand_align, align_text):
            return {**base, "circular": circular, "always_circular": always, "custom": False,
                    "plain_size": plain, "size": cand_size, "alignment": cand_align}
    return {**base, "circular": False, "always_circular": False, "custom": True,
            "plain_size": size_text, "size": size_text, "alignment": align_text}


def _used_libraries(op):
    """The libraries the node's code calls, for its default includes: an SDK node's own library, a custom node's
    named ones (code.uses)."""
    if not library_rule(op.library, "uses_own_library"):
        return [u for u in XLIBS if u in ((op.code.uses if op.code else None) or [])]
    return [op.library]


def form_derived(op):
    """The values the form shows but does not write: each state's size and alignment with its Height and Width,
    the default includes, and a multi-stream output's stream list."""
    states = []
    for st in op.states:
        size, alignment = state_formulas(st)
        states.append({"size": size, "alignment": alignment if alignment not in (None, "") else "soc_alignment",
                       "shape": state_rows_cols(size)})
    derived = {"states": states, "valueDims": _dims_needed(op), "valueStarters": rule_starters(op),
               "autoAxes": auto_axes(op)}
    try:
        comp = tisp_names(op.name if isinstance(op.name, str) and op.name.strip() else "unnamed")[0]
    except (ValueError, TypeError):
        comp = "unnamed"       # an invalid name: the checks report it
    if op.library in LIBRARY_INFO:
        derived["defaultIncludes"] = default_includes(comp, op.library, _used_libraries(op))
    var_in, var_out = variadic_sides(op)
    if var_out and op.inputs and op.outputs[0].split_axis in VARIADIC_LISTS:
        k = 0 if op.outputs[0].split_axis == "channels" else 1
        derived["streamList"] = stream_list_param(op.outputs[0].split_axis, op.inputs[0].axis_names()[k],
                                                  variadic_count_name(op, "outputs"))
    return derived
