"""The vocabulary the custom / internal operator tools and their intake forms share: one source.

The tools import these tuples; both forms get them from the tools' boot payload (GET /api/info,
`vocabulary`) and build their lists from it, so a value is added here once (see vocabulary()).
"""

# Libraries the node's constructor / exec() code may call (each one's common header is included).
CODE_LIBRARIES = ("audiolib", "dsplib", "fftlib", "mathlib")

# custom: the operator's TISP class is generated from the intake fields (Code, Library generation).
LIBRARIES = ("audiolib", "dsplib", "fftlib", "misc", "custom")
# The SDK libraries an internal operator may belong to ("custom" is the custom profile's, operator_generator.PROFILES).
INTERNAL_LIBRARIES = tuple(lib for lib in LIBRARIES if lib != "custom")
# A library that fixes the operator's category (gui.group): library -> its one group. The checks require it and the
# form locks its Category select to it (GET /api/info libraryGroups); other libraries choose or create a group.

import sys

# The rules that differ per library, in one table (a library not listed, or a key it omits, takes DEFAULT_LIBRARY_RULES).
#   id_window            inclusive ID range (the ID is also a multiple of 100); None: any
#   gui_group            the one category the library fixes (LIBRARY_GUI_GROUPS)
#   default_icon         the node icon when the spec names none
#   own_makefile         the node is built by its own makefile: always a build section, library_generation allowed
#   one_stream_per_port  no multi-port (variadic) inputs/outputs
#   plain_states         states are plain (no circular buffer), cleared on reset
#   testing_fields       the testing blocks (test, sdk_cases, pyeval) apply
#   uses_own_library     the node's own library is one of the libraries its code calls (so it has a kernel handle)
#   features             what the form switches off/on (operator_generator.BASE_FEATURES names)
DEFAULT_LIBRARY_RULES = {
    "id_window": None, "gui_group": None, "default_icon": "sineWave", "own_makefile": False,
    "one_stream_per_port": False, "plain_states": False, "testing_fields": True, "uses_own_library": True,
    "features": {"third_party_libs": False, "sdk_install": False, "handle_choice": False},
}
LIBRARY_RULES = {
    # No SDK kernel library behind it, so the kernel handle is optional
    "misc": {"uses_own_library": False,
             "features": {"third_party_libs": False, "sdk_install": False, "handle_choice": True, "uses_fft": False}},
    "custom": {"id_window": (600000, 1000000), "gui_group": "Custom", "default_icon": "image", "own_makefile": True,
               "one_stream_per_port": True, "plain_states": True, "testing_fields": False, "uses_own_library": False,
               "features": {"third_party_libs": True, "sdk_install": True, "handle_choice": True, "repo_target": False,
                            "shape_helpers": False, "uses_fft": False,
                            "category_choice": False, "testing_section": False, "sdk_cases": False, "pyeval": False,
                            "icon_upload": False, "multi_port": False, "circular_state": False,
                            "state_keep_values": False}},
}
LIBRARY_GUI_GROUPS = {lib: r["gui_group"] for lib, r in LIBRARY_RULES.items() if r.get("gui_group")}


def library_rule(library, key):
    """The rule `key` of `library` (DEFAULT_LIBRARY_RULES when the library does not set it)."""
    return LIBRARY_RULES.get(library, {}).get(key, DEFAULT_LIBRARY_RULES[key])

# gui.shapeWidget: the node shapes the signal-chain GUI draws. Blank: square, multiplexer or
# demultiplexer, from the ports (_node_shape).
NODE_SHAPES = ("square", "mediumSquare", "largeSquare", "and", "or", "buffer", "xor", "nand", "nor", "not", "xnor",
               "triangle", "pin", "invertedPin", "biDirectionalPin", "power", "ground", "resistor", "capacitor",
               "inductor", "multiplexer", "router", "demultiplexer", "circle", "diode", "zenerDiode", "schottkyDiode",
               "npnTransistor", "pnpTransistor", "nmosTransistor", "pmosTransistor", "npnTransistorWithCircle",
               "pnpTransistorWithCircle", "nmosTransistorWithCircle", "pmosTransistorWithCircle", "voltageSource",
               "currentSource", "oscillator", "voltageSourceVertical", "inductorVertical", "capacitorVertical",
               "resistorVertical")
# The shapes _node_shape picks from the ports; an imported master JSON keeps any other shape.
PORT_SHAPES = ("square", "multiplexer", "demultiplexer")
# gui.iconWidget: the icons the signal-chain GUI draws on a node. Blank: the form's default icon.
NODE_ICONS = ("image", "sineWave", "squareWave", "sawToothWave", "plusMinusHorizontal", "plusMinusVertical", "arrowRight",
              "gain", "mute", "merge", "split", "convert", "spectrum", "transpose", "hwIn", "hwOut", "fourArrowOut",
              "muteSpeaker", "muxSelect", "demuxSelect", "delayUnit", "gainTrim", "limiter", "balanceFader")
# test.signal_chain.category: the operator's one role in signal chains (standard is the default).
SIGNAL_CHAIN_CATEGORIES = ("standard", "dtype_converter", "shape_converter", "spectrum", "logic_mask")


def kernel_layouts():
    """The names a parameter's kernel_layout may take (the keys of tisp.common.descriptor_coeff_layout.
    KERNEL_COEFF_LAYOUTS), sorted; None when the TISP package cannot be imported."""
    # Importing tisp outside a venv re-execs the process into tisp.compiler_pipeline, so never try it there.
    if sys.prefix == sys.base_prefix:
        return None
    try:
        from tisp.common.descriptor_coeff_layout import KERNEL_COEFF_LAYOUTS
        return sorted(KERNEL_COEFF_LAYOUTS)
    except Exception:
        return None


def vocabulary(libraries=LIBRARIES) -> dict:
    """The lists a form builds its selects from (served in the tool's /api/info payload)."""
    return {"libraries": list(libraries), "codeLibraries": list(CODE_LIBRARIES),
            "nodeShapes": list(NODE_SHAPES), "nodeIcons": list(NODE_ICONS), "portShapes": list(PORT_SHAPES),
            "signalChainCategories": list(SIGNAL_CHAIN_CATEGORIES), "kernelLayouts": kernel_layouts() or []}
