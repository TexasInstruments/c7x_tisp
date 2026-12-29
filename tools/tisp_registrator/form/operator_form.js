"use strict";
// The Internal Operator form: the page and its fields. Every check, preview and import comes from
// tisp_wrapper_registration_tool.py, which serves this page (--serve): see api(), runPreview() and the imports.
const VERSION = 3;     // the autosave key; drafts saved under another version are deleted on load
const STORE = "internal-operator-intake-v" + VERSION;
const LAYOUTS = ["interleaved", "planar"];
const DEVICES = ["AM62D", "AM275"];
let LIBRARIES = [];
// What the tool offers (GET /api/info "features": operator_generator.Profile.form_features). The form gates
// every library-dependent control by these names, never by a library name; until the server answers all are on.
let FEATURES = null;
// The features per library (GET /api/info "libraryFeatures": operator_generator.features_for): the library chosen in
// the form narrows the features, so the gating follows the library select; without it FEATURES is used.
let LIBRARY_FEATURES = {};
// The one category a library fixes (GET /api/info "libraryGroups": spec/vocabulary.LIBRARY_GUI_GROUPS), used when the
// library has no "category_choice" feature
let LIBRARY_GROUPS = {};
// The functions a formula may call (GET /api/info formulaFunctions: descriptors/descriptor_eval.FORMULA_FUNCS)
let FORMULA_FUNCS = [];
// The stream's frame size and channel count: the axis names the signal chain generator binds to the stream (GET /api/info
// "streamAxes": spec/model.DEFAULT_AXES). The names here only serve until boot() has them; no other literal of them is used.
let STREAM = {samples: "num_samples", channels: "num_channels"};
const currentFeatures = () => LIBRARY_FEATURES[state?.info?.library] || FEATURES;
const feature = name => { const f = currentFeatures(); return !f || f[name] !== false; };
// A control a library switches off stays while the operator still uses it, so it can be turned off again
const featureOrUsed = (name, used) => feature(name) || !!used;
// The kernel handle _handle: always there in an SDK library node and in one whose code calls such a library (code.uses);
// a library with the "handle_choice" feature chooses otherwise
const handleFixed = () => !feature("handle_choice") || (state.code.uses || []).length > 0;
const hasHandle = () => handleFixed() || state.handle.needed === "yes";
// Show each [data-feature] element only when its feature is on, each [data-feature-off] element only when it is off
function applyFeatures() {
  document.querySelectorAll("[data-feature]").forEach(el => el.classList.toggle("hidden", !feature(el.dataset.feature)));
  document.querySelectorAll("[data-feature-off]").forEach(el => el.classList.toggle("hidden", feature(el.dataset.featureOff)));
}
// The fields the selected library fixes: a library the server lists, and the category of a library without a choice
function enforceLibrary(s) {
  if (LIBRARIES.length && !LIBRARIES.includes(s.info.library)) s.info.library = LIBRARIES[0];
  const fixed = LIBRARY_GROUPS[s.info.library];
  if (!feature("category_choice") && fixed) s.gui.group = fixed;
  return s;
}
// The lists below come from the server (GET /api/info vocabulary, set by boot(): spec/vocabulary.py).
let CODE_LIBS = [], NODE_SHAPES = [], NODE_ICONS = [], CHAIN_CATEGORIES = [], KERNEL_LAYOUTS = [];
// Signal data types a port may take (master JSON tensor dtypes, as in type_convert.json).
const DTYPES = [
  "int16", "int32", "float32", "float64",
  "int8", "uint8", "uint16", "uint32", "int64", "uint64"
];
const SCALAR_WIDGETS = ["textbox", "slider", "dropdown", "checkbox", "vertical_slider", "knob", "xy_pad", "polar_pad", "toggle", "radio", "counter", "level_meter"];
// A dropdown offers whole-number choices (the master JSON enum keys).
const DROPDOWN_TYPES = ["int32_t", "uint32_t", "bool"];
const ARRAY_WIDGETS = ["", "table", "dropdown", "slider", "checkbox", "file_picker", "vertical_slider", "knob", "toggle", "radio", "counter", "level_meter"];
// The shape / icon / library / signal chain category selects, built from the server's vocabulary (boot()); blank shape: from the ports / sineWave.
function applyVocabulary(v) {
  CODE_LIBS = v.codeLibraries || []; NODE_SHAPES = v.nodeShapes || []; NODE_ICONS = v.nodeIcons || [];
  CHAIN_CATEGORIES = v.signalChainCategories || []; LIBRARIES = v.libraries || []; KERNEL_LAYOUTS = v.kernelLayouts || [];
  const shape = document.querySelector('[data-k="gui.shape_widget"]');
  const icon = document.querySelector('[data-k="gui.icon_widget"]');
  const o = (x, l) => `<option value="${x}">${l}</option>`;
  const icons = o("", "sineWave (default)") + NODE_ICONS.map(x => o(x, x)).join("");
  shape.innerHTML = o("square", "square (default)") + o("", "(blank: from the ports)") + NODE_SHAPES.filter(x => x !== "square").map(x => o(x, x)).join("");
  if (icon.tagName !== "SELECT") icon.outerHTML = `<select data-k="gui.icon_widget">${icons}</select>`; else icon.innerHTML = icons;
  const lib = document.querySelector('[data-k="info.library"]');
  if (lib) lib.innerHTML = LIBRARIES.map(x => o(x, x)).join("");
  const category = document.querySelector('[data-k="signal_chain.category"]');
  if (category && CHAIN_CATEGORIES.length) category.innerHTML = CHAIN_CATEGORIES.map(x => o(x, x)).join("");
}
// The kernel layout select: none, the server's KERNEL_COEFF_LAYOUTS keys, and an imported name the server does not know
// (shown so it is not lost; the generator reports it).
function kernelLayoutOptions(cur) {
  const v = String(cur ?? "").trim();
  const names = v && !KERNEL_LAYOUTS.includes(v) ? [...KERNEL_LAYOUTS, v] : KERNEL_LAYOUTS;
  return `<option value=""${v ? "" : " selected"}>none</option>` + names.map(n => `<option value="${esc(n)}"${n === v ? " selected" : ""}>${esc(n)}${KERNEL_LAYOUTS.includes(n) ? "" : " (unknown)"}</option>`).join("");
}
// Widgets that take min / max, a step, and a whole-number precision.
const RANGE_WIDGETS = ["table", "slider", "text_input", "textbox", "number", "vertical_slider", "knob", "xy_pad", "polar_pad", "counter", "level_meter"];
const STEP_WIDGETS = ["slider", "vertical_slider", "knob", "xy_pad", "polar_pad", "counter"];
const PRECISION_WIDGETS = ["table", "slider", "text_input", "textbox", "number", "vertical_slider", "knob", "xy_pad", "polar_pad", "counter", "level_meter"];
const CHOICE_WIDGETS = ["dropdown", "checkbox", "toggle", "radio"];
let GUI_GROUPS = [];
// Category: the gui.group values of jsons (the server's GUI_GROUPS, set by boot()).
// "+ New group…" shows a text field for a category of the operator's own; newGroup keeps it open while it is empty.
const NEW_GROUP = "__new__";
let newGroup = false;
const IDENT = /^[A-Za-z_][A-Za-z0-9_]*$/;
// The values the server derives from the fields (state formulas, default includes, a stream list): runPreview()
let derived = {};
// Whether two formulas are the same text apart from spaces
const sameText = (a, b) => String(a ?? "").replace(/\s+/g, "") === String(b ?? "").replace(/\s+/g, "");

// A dimension expression: user's axis name/number or fallback name
const axisDimExpr = (v, dflt) => {
  const s = String(v ?? "").trim();
  // a computed axis (a formula) is the default name in formulas, as the server's axis_names
  return (!s || s === "same" || s === "sum" || s === "undefined" || !(IDENT.test(s) || /^\d+$/.test(s))) ? dflt : s;
};
// A row is dim1 in either layout (interleaved: the channels; planar: the samples), as every SDK operator's pitch
const helperInPitchFormula = (p = state?.inputs?.[0]) => "dim1 * dtype_size";
// The default pitch earlier drafts saved: the sample axis, a row only in planar layout; read back as the default
const isOldDefaultPitch = (formula, samples, elem = "dtype_size") =>
  String(formula ?? "").replace(/\s+/g, "") === `${axisDimExpr(samples, STREAM.samples)}*${elem}`.replace(/\s+/g, "");
const helperInSizeFormula = (p = state?.inputs?.[0]) =>
  `${axisDimExpr(p?.channels, STREAM.channels)} * ${axisDimExpr(p?.block_size, STREAM.samples)} * dtype_size`;
// An output whose data type is a parameter's, map's, or fixed has elements of out_dtype_size bytes
// Once every output states its C++ type (dtype_source), an output whose type is not input 1's has elements of out_dtype_size bytes
const outElem = o => (typeof o?.dtype_source === "string" ? (o.dtype_source ? "out_dtype_size" : "dtype_size")
  : (o?.dtype_relation && o.dtype_relation !== "same" ? "out_dtype_size" : "dtype_size"));
const refInputIdx = o => {
  if (!o || !o.same_as_input) return 0;
  if (o.same_as_input === true) return 0;
  if (typeof o.same_as_input === "number") return Math.max(0, o.same_as_input - 1);
  if (typeof o.same_as_input === "string") {
    const m = o.same_as_input.match(/\d+/);
    if (m) return Math.max(0, parseInt(m[0], 10) - 1);
  }
  return 0;
};
const refInput = (o, inputs = state?.inputs) => {
  const idx = refInputIdx(o);
  return inputs?.[idx] || inputs?.[0] || newInput();
};
// A parameter-typed output's starting Choices: the data types of the input it follows (every type with no input);
// more can be typed in
const inputDtypeChoices = o => {
  const d = state?.inputs?.length ? refInput(o).dtypes || [] : DTYPES;
  const types = DTYPES.filter(x => d.includes(x));
  return (types.length ? types : DTYPES).map(x => `${x}=${x}`).join(", ");
};
// Output o turned parameter-typed with no Choices yet: start them (and the default) from its input's data types
function fillDtypeChoices(o) {
  if (o.dtype_relation !== "parameter" || (o.dtype_choices ?? "").trim()) return;
  o.dtype_choices = inputDtypeChoices(o);
  const types = (parseDtypeChoices(o.dtype_choices) || []).map(([d]) => d);
  if (!types.includes(o.dtype_default)) o.dtype_default = types[0];
}
const helperOutPitchFormula = (n = 0, o = state?.outputs?.[n], in0 = state?.inputs?.[0]) =>
  `${o?.same_as_input ? "dim1" : "out_dim1"} * ${outElem(o)}`;
// The pitch box shows the default row over the Width box's name (interleaved: the channels, planar: the samples) and
// keeps dim1 underneath, so the master JSON stays right in either layout
const squash = v => String(v ?? "").replace(/\s+/g, "");
const pitchWidth = (side, port) => {
  const src = side === "outputs" && port?.same_as_input ? refInput(port) : port;
  const k = dimOrder()[1];
  const v = String(src?.[k] ?? "").trim();
  if (side === "outputs" && v === "sum") {
    const in0 = state?.inputs?.[0];
    const dflt = k === "channels" ? axisName(in0?.channels, STREAM.channels) : axisName(in0?.block_size, STREAM.samples);
    return `sum(${dflt})`;
  }
  return axisDimExpr(src?.[k], null);
};
const pitchElem = (side, port) => (side === "inputs" ? "dtype_size" : outElem(port));
const pitchDefault = (side, n, port) => (side === "inputs" ? helperInPitchFormula(port) : helperOutPitchFormula(n, port));
const shownPitch = (side, n, port, formula) => {
  const w = pitchWidth(side, port);
  return w && squash(formula) === squash(pitchDefault(side, n, port)) ? `${w} * ${pitchElem(side, port)}` : formula;
};
const typedPitch = (side, n, port, typed) => {
  const w = pitchWidth(side, port);
  return w && squash(typed) === squash(`${w}*${pitchElem(side, port)}`) ? pitchDefault(side, n, port) : typed;
};
const helperOutSizeFormula = (n = 0, o = state?.outputs?.[n], in0 = refInput(o)) => {
  if (o?.same_as_input) return `${axisDimExpr(in0?.channels, STREAM.channels)} * ${axisDimExpr(in0?.block_size, STREAM.samples)} * ${outElem(o)}`;
  const inCh = axisName(in0?.channels, STREAM.channels);
  const inSmp = axisName(in0?.block_size, STREAM.samples);
  if (o?.channels === "sum") {
    const smp = axisDimExpr(o?.block_size, inSmp);
    return `${smp} * sum(${inCh}) * ${outElem(o)}`;
  }
  if (o?.block_size === "sum") {
    const ch = axisDimExpr(o?.channels, inCh);
    return `sum(${inSmp}) * ${ch} * ${outElem(o)}`;
  }
  return `${axisDimExpr(o?.channels, "out_dim0")} * ${axisDimExpr(o?.block_size, "out_dim1")} * ${outElem(o)}`;
};

// Every port's default size and pitch formulas follow that port's own height and width names until the user writes
// the formula (its *_formula_custom flag): state and the visible boxes are refreshed together. A box being typed
// in is left alone.
function syncDefaultFormulas() {
  const sides = [["inputs", helperInSizeFormula, helperInPitchFormula],
    ["outputs", (n, p) => helperOutSizeFormula(n, p, refInput(p)), (n, p) => helperOutPitchFormula(n, p, refInput(p))]];
  for (const [side, sizeOf, pitchOf] of sides) {
    const input = side === "inputs";
    (state[side] || []).forEach((port, n) => {
      const dflt = {size_formula: input ? sizeOf(port) : sizeOf(n, port), pitch_formula: input ? pitchOf(port) : pitchOf(n, port)};
      for (const field of ["size_formula", "pitch_formula"]) {
        if (!port[field + "_custom"]) port[field] = dflt[field];
        const el = document.querySelector?.(`[data-k="${side}.${n}.${field}"]`);
        if (!el) continue;
        const shown = f => (field === "pitch_formula" ? shownPitch(side, n, port, f) : f);
        el.placeholder = shown(dflt[field]);
        if (el !== document.activeElement && !port[field + "_custom"]) el.value = shown(port[field]);
      }
    });
  }
}

// Port names are automatic: input0, input1, ... and output0, output1, ...
const newInput = () => ({description: "", dims: false, custom_shape: false, channels: STREAM.channels, channels_fixed: false,
  block_size: STREAM.samples, block_size_fixed: false, dtypes: ["float32"], variadic: false, stream_axis: "",
  size_formula: `${STREAM.channels} * ${STREAM.samples} * dtype_size`, pitch_formula: "dim1 * dtype_size",
  size_formula_custom: false, pitch_formula_custom: false});
const AXIS_DEFAULT = {get channels() { return STREAM.channels; }, get block_size() { return STREAM.samples; }};
// Data type relation: same (input0's), or parameter (a dropdown parameter of its own, as type_convert's output_dtype)
const newOutput = () => ({description: "", same_as_input: true, dims: false, custom_shape: false, channels: "", channels_fixed: false, block_size: "", block_size_fixed: false,
  dtype_relation: "same", dtype_parameter: "output_dtype", dtype_display_name: "", dtype_choices: "", dtype_default: "float32", dtype_description: "",
  variadic: false, split_axis: "channels",
  size_formula: `${STREAM.channels} * ${STREAM.samples} * dtype_size`, pitch_formula: "dim1 * dtype_size",
  size_formula_custom: false, pitch_formula_custom: false});
// A source operator (no inputs) has nothing to be "same as": its outputs own their shape and, below, a fixed type.
function outputWithoutInputs(o, in0) {
  sameAsInputOff(o, in0);
  if (o.dtype_relation === "same") {
    o.dtype_relation = "fixed";
    o.dtype_fixed = o.dtype_fixed || in0?.dtypes?.[0] || "float32";
  }
}
// Untick an output's Same shape as Input 1, starting from input0's axis names.
function sameAsInputOff(o, in0 = {}) {
  o.same_as_input = false;
  o.channels = axisName(in0.channels, STREAM.channels); o.channels_fixed = false;
  o.block_size = axisName(in0.block_size, STREAM.samples); o.block_size_fixed = false;
  o.custom_shape = true;
}

function restoreOutputFromVariadic() {
  const o = state?.outputs?.[0], in0 = state?.inputs?.[0];
  if (!o) return;
  o.custom_shape = undefined;      // detected when the port is drawn (applyShapes)
  if (o._prev_same_as_input !== undefined) {
    o.same_as_input = o._prev_same_as_input;
    delete o._prev_same_as_input;
  } else {
    o.same_as_input = true;
  }
  if (o._prev_channels !== undefined && o._prev_channels !== "sum") {
    o.channels = o._prev_channels;
    delete o._prev_channels;
  } else if (o.channels === "sum") {
    o.channels = inAxes()[0];
  }
  if (o._prev_channels_fixed !== undefined) {
    o.channels_fixed = o._prev_channels_fixed;
    delete o._prev_channels_fixed;
  } else {
    o.channels_fixed = isFixed(o.channels);
  }
  if (o._prev_block_size !== undefined && o._prev_block_size !== "sum") {
    o.block_size = o._prev_block_size;
    delete o._prev_block_size;
  } else if (o.block_size === "sum") {
    o.block_size = inAxes()[1];
  }
  if (o._prev_block_size_fixed !== undefined) {
    o.block_size_fixed = o._prev_block_size_fixed;
    delete o._prev_block_size_fixed;
  } else {
    o.block_size_fixed = isFixed(o.block_size);
  }
  if (o._prev_size_formula !== undefined) {
    o.size_formula = o._prev_size_formula;
    delete o._prev_size_formula;
  } else if (!o.size_formula_custom) {
    o.size_formula = helperOutSizeFormula(0, o, in0);
  }
  if (o._prev_pitch_formula !== undefined) {
    o.pitch_formula = o._prev_pitch_formula;
    delete o._prev_pitch_formula;
  } else if (!o.pitch_formula_custom) {
    o.pitch_formula = helperOutPitchFormula(0, o, in0);
  }
}
const newOutputDtype = () => {
  const {dtype_relation, dtype_parameter, dtype_display_name, dtype_choices, dtype_default, dtype_description} = newOutput();
  return {dtype_relation, dtype_parameter, dtype_display_name, dtype_choices, dtype_default, dtype_description};
};
// A data type dropdown's Choices as typed, value=label as every dropdown's ("float64=double, float32=float32")
// -> [[data type, label], ...], null when an entry is not data type=label
function parseDtypeChoices(text) {
  const pairs = parseChoices(text);
  return !pairs || pairs.some(([d, l]) => !d || !l) ? null : pairs;
}
// The intake's dtype_choices from an output's Choices: data types, or {data type: label} when one is labelled
// A multi-select dropdown: the selected values in the closed box, a checkbox per value when open. Rendering
// rebuilds the form on every change, so the paths of the open ones are kept (openMulti) and drawn open again.
const openMulti = new Set();
const openMore = new Set();  // parameter cards whose "More options" section the user opened
function poolHtml(path, all, selected) {
  const shown = all.filter(v => selected.includes(v));
  return `<details class="multi" data-multi="${path}"${openMulti.has(path) ? " open" : ""}><summary>`
    + (shown.length ? shown.join(", ") : `<span class="none">Select…</span>`) + `</summary><div class="multi-list">`
    + all.map(v => `<label><input type="checkbox" data-list="${path}" value="${v}"${selected.includes(v) ? " checked" : ""}> ${v}</label>`).join("")
    + `</div></details>`;
}
// Keeps an open list inside the window: below the box when it fits, else above it when there is more room there,
// and scrolling inside a height that fits.
function placeMulti(d) {
  const list = d.querySelector(".multi-list");
  if (!list || !d.open) return;
  d.classList.remove("up");
  list.style.maxHeight = "";
  const box = d.getBoundingClientRect(), need = list.scrollHeight + 4, margin = 8;
  const below = window.innerHeight - box.bottom - margin, above = box.top - margin;
  const up = need > below && above > below;
  d.classList.toggle("up", up);
  list.style.maxHeight = `${Math.max(80, Math.min(need, up ? above : below))}px`;
}
document.addEventListener("toggle", e => {        // a port's Details: remembered per port across re-renders
  const d = e.target;
  if (!d.matches?.("details.port-details")) return;
  const [side, n] = d.dataset.port.split(".");
  if (state[side]?.[+n]) state[side][+n].ui_details = d.open;
}, true);
document.addEventListener("toggle", e => {
  const d = e.target;
  if (!d.matches?.("details.multi")) return;
  d.open ? openMulti.add(d.dataset.multi) : openMulti.delete(d.dataset.multi);
  placeMulti(d);
}, true);
document.addEventListener("toggle", e => {
  const d = e.target;
  if (d.matches?.("details.more[data-more]")) d.open ? openMore.add(d.dataset.more) : openMore.delete(d.dataset.more);
}, true);
const placeOpenMulti = () => document.querySelectorAll("details.multi[open]").forEach(placeMulti);
window.addEventListener("resize", placeOpenMulti);
window.addEventListener("scroll", placeOpenMulti, {passive: true});
document.addEventListener("click", e => {          // a click elsewhere closes an open dropdown
  document.querySelectorAll("details.multi[open]").forEach(d => { if (!d.contains(e.target)) d.open = false; });
});

function dtypeChoicesIntake(text) {
  const pairs = parseDtypeChoices(text) || [];
  return pairs.some(([d, l]) => d !== l) ? Object.fromEntries(pairs) : pairs.map(([d]) => d);
}
// The intake's dtype_choices (a list, or {data type: label}) as the Choices text, value=label as every dropdown's
const dtypeChoicesText = c => (c === null || c === undefined ? DTYPES : Array.isArray(c) ? c : Object.entries(c))
  .map(e => (Array.isArray(e) ? `${e[0]}=${e[1]}` : `${e}=${e}`)).join(", ");
// The output's Data type relation: input0's data type (same), or a dropdown parameter it generates, shown in
// Parameters (Config) with its name, choices, default and description
// The first output whose data type is a parameter: it holds the parameter the others of that kind share (TOut)
const dtypeOwner = () => state.outputs.find(o => o.dtype_relation === "parameter") || null;
// Where each output's C++ type comes from (dtype_source, set on every output once any states it): "template" (its own
// template parameter and data type parameter: TOut for the first, TOut<n> for the others), "same:<j>" (the template
// parameter of output j, 0-based), "fixed" (its one data type) or "" (input 1's type, T). Not set (an older intake, or one output): every output whose
// type is not input 1's shares one TOut and one data type parameter.
const explicitOutputs = () => state.outputs.some(p => typeof p.dtype_source === "string");
const outSourceOf = p => typeof p.dtype_source === "string" ? p.dtype_source
  : p.dtype_relation && p.dtype_relation !== "same" ? "template" : "";
const outTemplates = () => state.outputs.flatMap((p, i) => outSourceOf(p) === "template" ? [i] : []);
const templateOutputNames = () => outTemplates().map(i => [i, outTemplateName(i)]).filter(([, n], x, a) => a.findIndex(e => e[1] === n) === x);
const outTemplateName = i => !explicitOutputs() || i === outTemplates()[0] ? "TOut" : `TOut${i}`;
// The outputs that each generate a data type parameter: the template outputs of a parameter relation (older: the one shared)
const dtypeOwners = () => explicitOutputs()
  ? state.outputs.filter(p => p.dtype_source === "template" && p.dtype_relation === "parameter") : [dtypeOwner()].filter(Boolean);
function normalizeOutputSources() {
  const outs = state.outputs;
  // dtype_input: the output has the type of input k (relation same, C++ type "Same as Input k"); independent of its shape
  outs.forEach(p => {
    const k = p.dtype_input;
    if (!(Number.isInteger(k) && k >= 0 && k < state.inputs.length && k !== primaryInput() && state.inputs.length > 1
          && !p.variadic && (p.dtype_relation || "same") === "same" && outs.length >= 1
          && (outs.length < 2 || outSourceOf(p) === ""))) delete p.dtype_input;
  });
  if (outs.length < 2) { outs.forEach(p => { delete p.dtype_source; }); return; }
  if (!explicitOutputs()) return;
  outs.forEach((p, i) => {
    const s = p.dtype_source, m = /^same:(\d+)$/.exec(s ?? "");
    if (!(s === "" || s === "template" || s === "fixed" || m)) p.dtype_source = "";
    if (m && (+m[1] === i || outs[+m[1]]?.dtype_source !== "template")) p.dtype_source = "";
  });
  const seen = new Set();
  outs.forEach((p, i) => {      // each template output with a parameter needs a parameter name of its own
    if (p.dtype_source !== "template" || p.dtype_relation !== "parameter") return;
    let name = String(p.dtype_parameter ?? "").trim();
    if (!name || seen.has(name)) { name = i ? `output${i}_dtype` : "output_dtype"; p.dtype_parameter = name; }
    seen.add(name);
  });
}
// The primary template input (T): the first input that is a template parameter
const primaryInput = () => Math.max(0, templateInputs()[0] ?? 0);
// Input k's C++ type name in the node: T / T<j> (its template or the one it shares), or its fixed type's C++ name
function inputTypeName(k) {
  const p = state.inputs[k], m = /^same:(\d+)$/.exec(p?.dtype_source ?? "");
  if (m) return templateName(+m[1]);
  if (p?.dtype_source === "fixed") return DTM_CPP[(p.dtypes || [])[0]] || "fixed";
  return templateName(k);
}
// The "C++ type" choices that follow an input: with several inputs "Same as Input k (<its type>)" for each; the
// primary template input's is "" (unchanged, T). One input: the single "Same as Input 1 (T)".
function inputTypeOptions() {
  if (state.inputs.length < 2) return [["", "Same as Input 1 (T)"]];
  const first = primaryInput();
  return state.inputs.map((_, k) => [k === first ? "" : `input:${k}`, `Same as Input ${k + 1} (${inputTypeName(k)})`]);
}
// Output n is given a source: the first choice makes every output state its own; the relation follows the source
function setOutputSource(n, value) {
  state.outputs.forEach(p => { p.dtype_source = outSourceOf(p); });
  const p = state.outputs[n];
  const mi = /^input:(\d+)$/.exec(value);
  if (mi) { value = ""; p.dtype_input = +mi[1]; } else delete p.dtype_input;
  p.dtype_source = value;
  p.dtype_relation = value === "template" ? (p.dtype_relation === "same" ? "parameter" : p.dtype_relation)
    : value === "fixed" ? "fixed" : "same";
  fillDtypeChoices(p);
  normalizeOutputSources();
  state.outputs.forEach((q, i) => {
    if (!q.size_formula_custom) q.size_formula = helperOutSizeFormula(i, q, refInput(q));
    if (!q.pitch_formula_custom) q.pitch_formula = helperOutPitchFormula(i, q, refInput(q));
  });
}
// Output n is removed: "same:j" of a later output moves down one; one that shared n is dropped back to input 1's type
function removeOutputSources(n) {
  state.outputs.forEach(p => {
    const m = /^same:(\d+)$/.exec(p.dtype_source ?? "");
    if (m) p.dtype_source = +m[1] > n ? `same:${+m[1] - 1}` : +m[1] === n ? "" : p.dtype_source;
  });
}
// The per-output "C++ type" dropdown: shown with several outputs
function outputSourceField(p, n, inputsOnly = false) {
  const base = outSourceOf(p);
  const cur = base === "" && Number.isInteger(p.dtype_input) ? `input:${p.dtype_input}` : base;
  const first = outTemplates().filter(j => j !== n)[0];
  const name = first === undefined || first > n || !explicitOutputs() ? "TOut" : `TOut${n}`;
  const opts = inputsOnly ? inputTypeOptions() : [...inputTypeOptions(), ["template", `Template parameter (${name})`],
    ...outTemplates().filter(j => j !== n).map(j => [`same:${j}`, `Same as Output ${j + 1} (${outTemplateName(j)})`]),
    ["fixed", "Fixed type (one data type)"]];
  return `
      <label class="f" data-field="outputs.${n}.dtype_source" title="Same as Input 1: the output has the input's data type; Template parameter: it has its own C++ template type and a data type setting of its own; Same as Output j: it shares output j's; Fixed type: it is one data type, not templated"><span>C++ data type (template)</span>
        <select data-k="outputs.${n}.dtype_source" data-s="1">${opts.map(([v, t]) => `<option value="${v}"${v === cur ? " selected" : ""}>${t}</option>`).join("")}</select></label>`;
}
function outputDtypeFields(p, n) {
  const owner = explicitOutputs() ? p : dtypeOwner() || p;
  const multi = state.outputs.length > 1, src = multi ? outSourceOf(p) : null;
  const dmapText = p.dtype_map && typeof p.dtype_map === "object"
    ? Object.entries(p.dtype_map).map(([k, v]) => `${k}=${v}`).join(", ")
    : String(p.dtype_map ?? "");
  const inputChoice = !multi && state.inputs.length > 1 && (p.dtype_relation || "same") === "same" && !p.variadic;
  return `${multi ? outputSourceField(p, n) : inputChoice ? outputSourceField(p, n, true) : ""}
      ${multi && src !== "template" ? "" : `<label class="f" title="same: the output takes input0's data type. parameter: a dropdown parameter sets it (as type_convert's output_dtype), generated in Parameters (Config). map: input data type to output data type mapping (as logicalComparator). fixed: constant output data type. The node takes it as a second template type, TOut">
        <span>Type relation</span><select data-k="outputs.${n}.dtype_relation">
        ${multi || !state.inputs.length ? "" : opt("same", p.dtype_relation, "same")}${opt("parameter", p.dtype_relation, "parameter")}${opt("map", p.dtype_relation, "map")}${opt("fixed", p.dtype_relation, "fixed")}</select></label>`}
      ${p.dtype_relation === "parameter" ? `<div class="f"><span class="lbl">Data type parameter</span>
        <div style="padding-top: 8px;"><code>${esc(String(owner.dtype_parameter ?? "").trim() || "—")}</code>, in Parameters (Config)${owner === p ? "" : ", shared"}</div></div>` : ""}
      ${p.dtype_relation === "map" ? `<label class="f wide" title="Mapping from each input data type to its output data type (e.g. int8=uint8, float32=uint32)">
        <span>Output type per input type (in=out, comma-separated) <b>*</b></span>
        <input type="text" data-k="outputs.${n}.dtype_map" value="${esc(dmapText)}" placeholder="int8=uint8, uint8=uint8, float32=uint32, ..."></label>` : ""}
      ${p.dtype_relation === "fixed" ? `<label class="f" title="Constant output data type">
        <span>Fixed output data type <b>*</b></span>
        <select data-k="outputs.${n}.dtype_fixed">${DTYPES.map(d => opt(d, p.dtype_fixed || "float32")).join("")}</select></label>` : ""}`;
}
// A parameter row's heading ("Parameter 3 · ID 1"), a badge beside it, a read-only field, and a row whose
// fields are greyed out but those named in keep (one the form generates and keeps in step: bypassMode,
// num_inputs / num_outputs, whose name and parameter name stay editable)
const paramHead = (num, id = null) => `<span class="num">Parameter ${num}${id === null ? "" : ` · ID ${id}`}</span>`;
const badge = text => `<span class="phase" style="color:var(--accent);border-color:var(--accent)">${text}</span>`;
const roField = (label, value, wide = false) =>
  `<label class="f${wide ? " wide" : ""}"><span>${label}</span><input type="text" disabled value="${esc(value)}"></label>`;
const lockRow = (html, keep = []) => html.replace(/<(input|select)\b([^>]*)>/g, (field, tag, attrs) =>
  (keep.some(k => attrs.includes(`data-k="${k}"`)) ? field : `<${tag} disabled${attrs}>`));
// A multi-stream count's GUI name, as the SDK's (concat "Input Ports", split "Output Ports")
const COUNT_NAMES = {inputs: "Input Ports", outputs: "Output Ports"};
// The stream list follows the multi-stream count, before the config parameters the user adds; Output 1's
// data type follows them all
const streamListShown = () => varOut() && !!state.outputs[0];
const streamListRowNum = () => state.build.filter(p => p.is_variadic_count).length + 1;
const dtypeRowNum = () => state.build.length + 1 + (streamListShown() ? 1 : 0) + (layoutRequired() ? 1 : 0);

// The stream list a multi-stream output generates (master JSON config_params out_<axis>_list, as split's
// out_channels_list): each stream's extent on the split axis, set by the signal chain; shown read-only
function streamListRows() {
  const o = state.outputs[0];
  if (!streamListShown()) return "";
  const e = derived.streamList;
  if (!e) return '<div class="row" id="stream-list-row"></div>';
  return `
    <div class="row" id="stream-list-row"><div class="row-head">${paramHead(streamListRowNum())}${badge("Multi-port output stream list")}</div>
    <div class="grid">
      ${roField("Name", e.name)}${roField("Parameter name", e.parameter_name)}${roField("GUI widget", e.gui.widget)}
      ${roField("Type", "int32_t")}${roField("Kind", "Array value")}
      ${roField("Size (elements)", e.shape_spec.replace(/^\[|\]$/g, ""))}${roField("Default value", String(e.default))}
      ${roField("Description", e.description, true)}
    </div></div>`;
}
// The parameter an output's Type relation generates (master JSON config_params: a string dropdown, not tunable)
function dtypeParamRows() {
  return dtypeOwners().map(p => {     // one parameter: every parameter-typed output's (TOut); each template output's when set per output
    const n = state.outputs.indexOf(p);
    if (p.dtype_relation !== "parameter") return "";
    const choices = (parseDtypeChoices(p.dtype_choices) || []).map(([d]) => d).filter(d => DTYPES.includes(d));
    return `
    <div class="row"><div class="row-head">${paramHead(dtypeRowNum())}${badge(`Output ${n + 1} data type`)}</div>
    <div class="grid">
      <label class="f" title="Shown in the GUI: the master JSON name (default: the parameter name)"><span>Name</span>${txt(`outputs.${n}.dtype_display_name`, p.dtype_display_name, String(p.dtype_parameter ?? "").trim() || "Output Data Type")}</label>
      <label class="f" data-field="outputs.${n}.dtype_parameter" title="The identifier: the master JSON parameter_name"><span>Parameter name <b>*</b></span>${txt(`outputs.${n}.dtype_parameter`, p.dtype_parameter, "output_dtype")}</label>
      <label class="f"><span>Type</span><input type="text" disabled value="string (data type)"></label>
      <label class="f" data-field="outputs.${n}.dtype_default"><span>Default data type</span><select data-k="outputs.${n}.dtype_default">
        ${choices.map(d => opt(d, choices.includes(p.dtype_default) ? p.dtype_default : choices[0])).join("")}</select></label>
      <label class="f"><span>GUI widget</span><select disabled><option selected>dropdown</option></select></label>
      <label class="f wide" data-field="outputs.${n}.dtype_choices" title="The data types the dropdown offers, as data type=label, comma separated (float64=double, float32=float32); the data types are ${DTYPES.join(", ")}">
        <span>Choices <b>*</b></span><input type="text" data-k="outputs.${n}.dtype_choices" value="${esc(p.dtype_choices ?? "")}" placeholder="${esc(inputDtypeChoices(p))}"></label>
      <label class="f wide"><span>Description</span>${txt(`outputs.${n}.dtype_description`, p.dtype_description, `Data type of ${portName("output", n)}.`)}</label>
    </div></div>`;
  }).join("");
}
// The two axes as the intake names them, with their port field and their position in inAxes().
const STREAM_AXES = ["channels", "samples"];
const AXIS_FIELD = {channels: "channels", samples: "block_size"};
const streamAxis = () => (varIn() && STREAM_AXES.includes(state.inputs[0].stream_axis) ? state.inputs[0].stream_axis : null);
// A variadic side (see Inputs & Outputs): its stream count, and the names that hold
// one value per stream when formulas are evaluated (they cannot size anything).
const varIn = () => state.inputs.length === 1 && !!state.inputs[0].variadic;
const varOut = () => state.outputs.length === 1 && !!state.outputs[0].variadic;
const countNames = () => [...(varIn() ? ["num_inputs"] : []), ...(varOut() ? ["num_outputs"] : [])];
const portName = (kind, n) => `${kind}${n}`;
// An axis is a name (variable) or a positive whole number (fixed).
const isFixed = v => isInt(v) && parseInt(v, 10) > 0;
// A computed axis (a formula, input 1 only) has the default name in formulas, as the generator's axis_names.
const axisName = (v, dflt) => (isFixed(v) || !IDENT.test(String(v ?? "").trim()) ? dflt : String(v).trim());
const inAxes = () => { const p = state.inputs[0] || newInput();
  return [axisName(p.channels, STREAM.channels), axisName(p.block_size, STREAM.samples)]; };
// A state's alignment is soc_alignment (the SoC's buffer alignment, the formula name) unless the node needs more.
const SOC_ALIGNMENT = "soc_alignment";
// A circular state is circular when CIRCULAR_MODE == 1 (the config parameter the form adds), or always.
const CIRCULAR_MODE = "mode";
const CIRCULAR_WHEN = `${CIRCULAR_MODE} == 1`;

function formatStatePlainSize(rows, cols) {
  const r = String(rows ?? "").trim() || "1";
  const c = String(cols ?? "").trim() || STREAM.samples;
  const wrap = expr => {
    const e = expr.trim();
    if (!e) return "1";
    if (/^[a-zA-Z_]\w*$/.test(e) || (e.startsWith("(") && e.endsWith(")"))) return e;
    return `(${e})`;
  };
  if (r === "1") {
    return `${wrap(c)} * dtype_size`;
  }
  return `${wrap(r)} * ${wrap(c)} * dtype_size`;
}

function updateStateFormulas(st) {
  const plain = formatStatePlainSize(st.rows, st.cols);
  st.plain_size = plain;
  if (!st.circular) {
    st.size = plain;
    st.alignment = SOC_ALIGNMENT;
  }
  // A circular state's size and alignment are written by the server from the plain size (applyDerived)
}

const newState = () => {
  const st = {name: "", rows: "1", cols: STREAM.samples, plain_size: "", size: "", alignment: SOC_ALIGNMENT,
    circular: false, always_circular: false, circular_when: CIRCULAR_WHEN, custom: false, description: "",
    clear_on_reset: true};
  updateStateFormulas(st);
  return st;
};

// The mode config parameter a state circular in one mode needs: added when one is, removed when none is.
function syncCircularMode() {
  // A custom state still written over the generated mode keeps it (it is not added for one)
  const uses = st => new RegExp(`\\b${CIRCULAR_MODE}\\b`).test(String(st.size ?? "") + " " + String(st.alignment ?? ""));
  const need = state.states.some(st => !st.custom && st.circular && !st.always_circular)
    || (state.build.some(p => p.circular_mode) && state.states.some(st => st.custom && uses(st)));
  if (need && !state.build.some(p => p.name === CIRCULAR_MODE)) {
    state.build.push({...newParam(), name: CIRCULAR_MODE, value: "0", gui_widget: "dropdown", choices: "0=Linear, 1=Circular",
      tooltip: "Buffer addressing: 0 = linear, 1 = circular (ring buffer, C7x streaming-engine circular addressing)",
      circular_mode: true});
  } else if (!need) state.build = state.build.filter(p => !p.circular_mode);
}
// A codegen value's default name: its parameter name in Title Case (enable_mma -> Enable Mma), as the generators write it
const titleCaseName = n => String(n ?? "").replace(/_/g, " ").replace(/\w\S*/g, w => w[0].toUpperCase() + w.slice(1).toLowerCase());
// A parameter's Kind: scalar (one value), array (coefficient array) or constant (codegen value, config only)
const paramKind = p => (p.codegen ? "constant" : p.array ? "array" : "scalar");
// A scalar's templated data type (descriptor dtype {"mode": "map", ...}): src fixed (the Data Type, which may be Same as
// Input k / Output k) or param (from another parameter's value); rows are key -> data type; sig tells when to refill them
const newDtm = () => ({src: "fixed", param: "", rows: [], sig: "fixed|"});
const newParam = () => ({dtm: newDtm(), name: "", display_name: "", type: "int32_t", array: false, size: "", value: "", gui_widget: "text_input", tooltip: "", choices: "",
  min: "", max: "", step: "", file_type: "csv", placeholder: "", precision: "", xy_pad: "", xy_axis: "x", xy_labels: ["", ""],
  xy_corners: false, polar_targets: "", codegen: false, shape_only: false,
  list_description: "", gui_columns: "", gui_stage_configs: "", gui_grouping: "", gui_validate: "", kernel_layout: "", cond: []});
// is_interleaved's fields in the Operator Spec: only what differs from the template (default 1, standard text)
const layoutOut = l => {
  const o = {};
  if (String(l.default ?? "1").trim() === "0") o.default = 0;
  if (String(l.tooltip ?? "").trim()) o.tooltip = l.tooltip.trim();
  const pairs = String(l.enum ?? "").trim() ? parseChoices(l.enum) : null;
  if (pairs) o.enum = Object.fromEntries(pairs);       // an imported descriptor's own labels: the server reports them
  return o;
};
// is_interleaved is a config parameter whenever the operator supports both layouts (every input then has a
// per-layout shape), unless an imported layout-free descriptor declared none; the server adds it by itself,
// the form sends only the fields the user changed.
const layoutRequired = () => ["interleaved", "planar"].every(l => state.info.layouts.includes(l)) && !state.layout?.suppress;
const layoutRowNum = () => state.build.filter(p => p.is_variadic_count).length + (streamListShown() ? 1 : 0) + 1;
function layoutIntake() {
  const both = ["interleaved", "planar"].every(l => state.info.layouts.includes(l));
  if (both && state.layout?.suppress) return {layout_param: false};
  const o = layoutRequired() ? layoutOut(state.layout) : {};
  return Object.keys(o).length ? {layout_param: o} : {};
}
// The is_interleaved row of the Config list: name, parameter name, type, widget and labels are fixed (auto)
function layoutRows() {
  if (!layoutRequired()) return "";
  const l = state.layout, d = String(l.default ?? "1").trim() === "0" ? "0" : "1";
  return `
    <div class="row" id="layout-row"><div class="row-head">${paramHead(layoutRowNum())}${badge("Auto: node layout")}</div>
    <div class="grid">
      ${roField("Name", "Interleaved Layout")}${roField("Parameter name", "is_interleaved")}${roField("Type", "int32")}
      ${roField("GUI widget", "dropdown")}
      <label class="f"><span>Default</span><select data-k="layout.default"><option value="1"${d === "1" ? " selected" : ""}>1 (interleaved)</option><option value="0"${d === "0" ? " selected" : ""}>0 (planar)</option></select></label>
      ${roField("Labels (fixed)", "0=Planar, 1=Interleaved", true)}
      <label class="f wide"><span>Tooltip</span>${txt("layout.tooltip", l.tooltip, LAYOUT_TEXT)}</label>
    </div></div>`;
}
const LAYOUT_TEXT = "0 = planar [channels, samples], 1 = interleaved [samples, channels].";
// A parameter's Allowed in the form is one text: "symbol: expr | expr; symbol: expr" (the master JSON's {symbol: [expr, ...]})
const axesParse = t => {
  const out = {};
  for (const part of String(t ?? "").split(";").map(x => x.trim()).filter(Boolean)) {
    const m = part.match(/^([A-Za-z_]\w*)\s*:\s*(.+)$/);
    if (!m) return String(t).trim();      // as typed: the generator reports it
    out[m[1]] = m[2].split("|").map(x => x.trim()).filter(Boolean);
  }
  return Object.keys(out).length ? out : undefined;
};
// Axes in the form are rows {k: name, v: text}: computed "name" + formula, allowed "name" + "expr | expr"
// (the master JSON's {name: formula} and {name: [expr, ...]}).
const axesRows = (a, join) => a && typeof a === "object" ? Object.entries(a).map(([k, v]) => ({k, v: join ? [].concat(v).join(" | ") : String(v)})) : [];
const axesObject = (rows, conv) => {
  const out = {};
  for (const r of rows || []) {
    const k = String(r.k ?? "").trim(), v = String(r.v ?? "").trim();
    if (k || v) out[k] = conv(v);           // a row missing its name or value is sent as typed: the generator reports it
  }
  return Object.keys(out).length ? out : undefined;
};
const axesIntake = a => {
  const computed = axesObject(a.computed, v => v);
  const allowed = axesObject(a.allowed, v => v.split("|").map(x => x.trim()).filter(Boolean));
  return computed || allowed ? {...(computed ? {computed} : {}), ...(allowed ? {allowed} : {})} : null;
};
const AXES_ROW = {
  computed: ["Formula", "A formula over the port axes, parameters and per-stream lists, e.g. sum(num_channels)"],
  allowed: ["Values", "The values the axis may take, separated by |, e.g. 1 | num_channels"],
};
// The automatic axes (derived.autoAxes, from the server): read-only rows above the editable ones; a user
// row of the same name overrides one.
function autoAxesHtml() {
  const mine = new Set((state.shape_helpers.computed || []).map(r => String(r.k ?? "").trim()));
  return (derived.autoAxes || []).map(a => {
    const over = mine.has(a.name);
    return `<div class="dm-row ax-row ax-auto${over ? " ax-over" : ""}" title="Derived from the array's size; add a computed axis with the same name to override">
      <input type="text" value="${esc(a.name)}" disabled><input type="text" class="ax-v" value="${esc(a.formula)}" disabled>
      <span class="ax-tag">${over ? "overridden · " : ""}auto · from ${esc(a.source)}</span></div>`;
  }).join("");
}
function renderAxes() {
  // Hidden for a library without shape helpers (custom), unless its spec carries some: they stay visible to be removed
  const own = ["computed", "allowed"].some(kind => (state.shape_helpers[kind] || []).some(r => String(r.k ?? "").trim() || String(r.v ?? "").trim()));
  document.getElementById("sec-axes").classList.toggle("hidden", !featureOrUsed("shape_helpers", own));
  for (const kind of ["computed", "allowed"]) {
    document.getElementById(`axes-${kind}`).innerHTML = (kind === "computed" ? autoAxesHtml() : "") + (state.shape_helpers[kind] || []).map((r, i) =>
      `<div class="dm-row ax-row"><input type="text" data-k="shape_helpers.${kind}.${i}.k" value="${esc(r.k)}" placeholder="Name" spellcheck="false" title="The axis name">
      <input type="text" class="ax-v" data-k="shape_helpers.${kind}.${i}.v" value="${esc(r.v)}" placeholder="${AXES_ROW[kind][0]}" spellcheck="false" title="${esc(AXES_ROW[kind][1])}">
      <button type="button" class="small" data-ax-del="${kind}.${i}" title="Remove this axis">&times;</button></div>`).join("");
  }
}
// Parameter types of the TISP node constructors (tisp/includes/TISP_*.hpp).
const PARAM_TYPES = [
  ["int8_t", "int8_t"], ["uint8_t", "uint8_t"],
  ["int16_t", "int16_t"], ["uint16_t", "uint16_t"],
  ["int32_t", "int32_t"], ["uint32_t", "uint32_t"],
  ["int64_t", "int64_t"], ["uint64_t", "uint64_t"],
  ["float", "float"], ["double", "double"], ["bool", "bool"],
  ["T", "Same as Input"], ["TOut", "Same as Output"],
  ["string", "string (text)"],
];
// A text parameter (a const char* field in the node; "const char*" is accepted as a spelling): a scalar whose
// default is literal text (written as a C string, never evaluated); no array, min / max, choices or numeric widget.
const isStringType = t => t === "string" || String(t || "").replace(/\s+/g, "") === "constchar*";
// Coefficient arrays (embedded_params) support all tensor dtypes and the node's template parameters: T, T<k> (a
// template input) and TOut, TOut<k> (a templated output).
const ARRAY_TYPES = [
  "int8_t", "uint8_t", "int16_t", "uint16_t", "int32_t", "uint32_t",
  "int64_t", "uint64_t", "float", "double", "T", "TOut",
];
const isTemplateType = t => /^(T|TOut)\d*$/.test(t || "");
const isArrayType = t => ARRAY_TYPES.includes(t) || isTemplateType(t);
// A scalar's map targets: the schema's scalar_dtype_name (string aside)
const DTM_TYPES = ["float32", "float64", "bool", "int8", "uint8", "int16", "uint16", "int32", "uint32", "int64", "uint64"];
const DTM_CPP = {float32: "float", float64: "double", bool: "bool", int8: "int8_t", uint8: "uint8_t", int16: "int16_t", uint16: "uint16_t",
  int32: "int32_t", uint32: "uint32_t", int64: "int64_t", uint64: "uint64_t"};
const dtmEligible = p => !p.codegen && !p.is_variadic_count && !isFilePicker(p);
const dtmActive = p => dtmEligible(p) && !!p.dtm && p.dtm.src !== "fixed";
// The C++ types a parameter may take: its data type, or every data type of its map
const candTypes = p => {
  const c = dtmActive(p) ? [...new Set(p.dtm.rows.map(r => DTM_CPP[r.v]).filter(Boolean))] : [];
  return c.length ? c : [p.type];
};
const isFloatOrTpl = p => candTypes(p).some(t => t === "float" || t === "double" || isTemplateType(t));
// The type the rest of the form (and the intake's type) sees: an integer candidate when any, else the first
function dtmSyncType(p) {
  if (!dtmActive(p)) return;
  const c = candTypes(p);
  if (!c.includes(p.type) || !/^u?int/.test(p.type)) p.type = c.find(t => /^u?int/.test(t)) || c[0];
}
// Scalar parameters with a fixed data type, other than p: what "From parameter" may name (for an array too)
const dtmParams = p => [...state.build, ...state.runtime].filter(q => q !== p && !q.array && dtmEligible(q) && !dtmActive(q) && String(q.name ?? "").trim());
// Refill the rows when the named parameter changed: from its enum keys
function dtmPrefill(p) {
  const d = p.dtm ||= newDtm();
  const sig = "param|" + d.param;
  if (d.sig === `loaded:param:${d.param}`) {   // as imported: keep its rows
    d.sig = sig;
    return;
  }
  if (d.sig === sig) return;
  d.sig = sig;
  const old = new Map(d.rows.map(r => [r.k, r.v]));
  const q = dtmParams(p).find(x => x.name === d.param);
  const keys = q ? [...(cdChoiceKeys(q) || [])] : [];
  d.rows = keys.map(k => ({k, v: old.get(k) || "int32"}));
}
function dtmRowsHtml(kind, n, p) {
  const d = p.dtm, at = `${kind}.${n}.dtm`;
  const params = dtmParams(p);
  const rows = d.rows.map((r, i) => `<div class="dm-row"><input type="text" data-k="${at}.rows.${i}.k" value="${esc(r.k)}" placeholder="0">
    <span>&rarr;</span><select data-k="${at}.rows.${i}.v" data-s="1">${DTM_TYPES.filter(t => !(p.array && t === "bool")).map(t => opt(t, r.v)).join("")}</select>
    <button type="button" class="small" data-dm-del="${at}.${i}">Remove</button></div>`).join("");
  return `<div class="f wide dm" data-field="${kind}.${n}.dtype_map_spec" title="Optional: the parameter's data type follows the value of another parameter (descriptor dtype mode map)">
    <label class="f"><span>From parameter <b>*</b></span><select data-k="${at}.param" data-s="1">
      ${opt("", d.param, "(choose)")}${params.map(q => opt(q.name, d.param, q.name)).join("")}${d.param && !params.some(q => q.name === d.param) ? opt(d.param, d.param, `${d.param} (not a fixed-type scalar parameter)`) : ""}</select></label>
    <span class="lbl">Parameter value &rarr; data type</span>${rows || "<i>no rows</i>"}
    <div><button type="button" class="small" data-dm-add="${at}">Add row</button></div></div>`;
}
// A parameter's Data Type choices (scalar and array): the fixed types, then "Same as Input k (T<k>)" for each template
// input and "Same as Output k (TOut<k>)" for each templated output (plain "Same as Input" / "Same as Output" when there is
// one, on port 1). An input that shares a template input's type (C++ type "Same as Input j") is listed too, "Same as Input
// k (T)" with the type of the input it shares (an alias: it never shows as the selected one). A scalar and an array both take
// these; Config and TunableParams take any of them.
function arrayParamTypes(current, kind) {
  const ins = templateInputs(), outs = templateOutputNames();
  const sharers = k => state.inputs.flatMap((p, j) => +(/^same:(\d+)$/.exec(p.dtype_source ?? "") ?? [])[1] === k && j !== k ? [j] : []);
  const inOpts = ins.length ? ins.flatMap(k => [[templateName(k), ins.length > 1 || k !== 0 || sharers(k).length
    ? `Same as Input ${k + 1} (${templateName(k)})` : "Same as Input"],
    ...sharers(k).map(j => [templateName(k), `Same as Input ${j + 1} (${templateName(k)})`, true])]) : [["T", "Same as Input"]];
  const outOpts = outs.length ? outs.map(([k, name]) => [name, outs.length > 1 || k !== 0
    ? `Same as Output ${k + 1} (${name})` : "Same as Output"]) : [["TOut", "Same as Output"]];
  // A string parameter is build-time only (a Config field): a runtime parameter does not offer it.
  const fixed = PARAM_TYPES.filter(([v]) => v !== "T" && v !== "TOut" && !(kind === "runtime" && isStringType(v)));
  const opts = [...fixed, ...inOpts, ...outOpts];
  return current && !opts.some(([v]) => v === current)
    ? [...opts, [current, `${current} (not a template parameter)`]] : opts;
}
const UINT_MAX = 4294967295;
const isArray = p => !!p.array;
const widgetsFor = p => {
  if (p.is_variadic_count) return ["text_input", "dropdown", "slider"];
  if (isStringType(p.type)) return ["text_input"];
  if (isArray(p)) return ARRAY_WIDGETS.filter(Boolean);     // the same list the generator accepts (model.ARRAY_WIDGETS)
  if (p.type === "bool") return ["dropdown", "checkbox", "toggle"];
  return ["dropdown", "slider", "text_input", "checkbox", "vertical_slider", "knob", "xy_pad", "polar_pad", "toggle", "radio", "counter", "level_meter"];
};
// A bool or a dropdown takes no min / max: its values (choices) are the allowed ones.
// A file picker array takes its values from a .csv file: no default, min or max.
const isFilePicker = p => p.gui_widget === "file_picker";
const hasRange = p => !p.codegen && RANGE_WIDGETS.includes(p.gui_widget) && p.type !== "bool" && !isStringType(p.type);
const hasChoices = p => !p.codegen && CHOICE_WIDGETS.includes(p.gui_widget);
// "0=Off, 1=Soft" -> [["0", "Off"], ["1", "Soft"]]; null when a pair has no "=".
function parseChoices(text) {
  const pairs = String(text ?? "").split(",").map(x => x.trim()).filter(Boolean).map(x => {
    const k = x.indexOf("="); return k < 0 ? null : [x.slice(0, k).trim(), x.slice(k + 1).trim()]; });
  return pairs.includes(null) ? null : pairs;
}

function blank() {
  return {
    info: {name: "", display_name: "", id: "", library: "audiolib", uses_fft: false, description: "", doc_path: "",
      layouts: ["interleaved"], default_layout: "interleaved", devices: ["AM62D", "AM275"]},
    gui: {group: "Utilities", icon_widget: "", shape_widget: "square"},
    inputs: [newInput()], outputs: [newOutput()], states: [],
    shape_helpers: {computed: [], allowed: []},
    scratch: {needed: "no", size: "", description: ""}, handle: {needed: "yes"}, build: [], bypass: false, runtime: [],
    bypass_description: "",
    inplace: false,       // the output buffer is the input buffer (memory.inplace): enforceInplace
    // is_interleaved, the node's layout as a config parameter, added automatically (layoutRequired): its text
    // over the canonical template (the labels are fixed). suppress: an imported layout-free descriptor with none.
    layout: {default: "1", tooltip: "", enum: "", suppress: false},
    template_output_only: false,
    template_input: 0,
    code: {includes: "", construction_code: "", execute_code: "", apply_params_code: "", uses: []},
    libgen: {lib_files: {}, header_paths: [], host_build: "no", host_lib: "", host_lib_files: {}},
    // tvm.pyeval: model is the model class's dotted path, args one "name: expression" per line
    pyeval: {model: "", args: ""},
    // test.sdk_cases: config is one "name: expression" per line
    sdk_cases: {csv: "", where: "", import: "", config: ""},
    // test.tolerance (tolerance of signal chains with integer I/O, not the sdk_cases tolerance) and
    // test.signal_chain (ranges: parameter -> generator rule, edited by renderValueRules); a field left blank takes the
    // generator's default
    tolerance: {lsb: "", scale_param: ""},
    signal_chain: {category: "standard", spectrum_role: "enter", ranges: {}, stateful: "false", stateful_manual: false, dru_offloaded: false, max_channels: "", internal: false, conversions: {},
      input_range: {on: false, min: "", max: "", exclude_zero: false}},
  };
}

// The Signal chain tests tolerance fields as the Operator Spec's tolerance (test.tolerance): only the fields
// given, the server fills the defaults; null when every field is blank.
function toleranceIntake(tl) {
  const t = k => String(tl?.[k] ?? "").trim();
  const out = {
    ...(t("lsb") ? {lsb: numOr(t("lsb"))} : {}),
    ...(t("scale_param") ? {scale_param: t("scale_param")} : {}),
  };
  return Object.keys(out).length ? out : null;
}
// A master JSON's test.tolerance block as the tolerance fields (defaults shown blank)
function toleranceForm(block) {
  const b = block && typeof block === "object" ? block : {};
  const str = v => (v === null || v === undefined ? "" : String(v));
  return {lsb: b.lsb ? str(b.lsb) : "", scale_param: str(b.scale_param)};
}
// The Signal chain tests values as the Operator Spec's signal_chain (test.signal_chain): only the fields given,
// the server fills the defaults; null when blank. A rule that is not valid JSON is passed on as
// text, for the server's check to report.
function signalChainIntake(sc) {
  const ranges = Object.fromEntries(Object.entries(sc?.ranges && typeof sc.ranges === "object" ? sc.ranges : {})
    .map(([k, rule]) => [k.trim(), rule]).filter(([k]) => k));
  const category = String(sc?.category ?? "standard").trim() || "standard";
  const out = {category};
  if (category === "spectrum") out.spectrum_role = String(sc?.spectrum_role ?? "enter").trim() || "enter";   // the spectrum category's own field
  if (category === "dtype_converter") {        // conversions belong to a dtype converter only: the supported dtypes all-to-all, minus the unticked pairs
    const conv = effectiveConversions(sc);
    if (Object.keys(conv).length) out.conversions = conv;
  }
  out.ranges = ranges;
  out.stateful = String(sc?.stateful ?? "false").trim() === "true";     // always written
  if (sc?.dru_offloaded === true) out.dru_offloaded = true;   // unticked (default): left out
  if (sc?.internal) out.internal = true;
  const mc = String(sc?.max_channels ?? "").trim();
  if (mc !== "") out.max_channels = numOr(mc);
  const ir = sc?.input_range;
  if (ir?.on) {
    const range = {};
    for (const k of ["min", "max"]) if (String(ir[k] ?? "").trim() !== "") range[k] = numOr(String(ir[k]).trim());
    if (ir.exclude_zero) range.exclude_zero = true;
    if (Object.keys(range).length) out.input_range = range;
  }
  return out;
}
// The supported data types of the node: its first input's, in the vocabulary's order
const supportedDtypes = () => DTYPES.filter(d => (state.inputs[0]?.dtypes || []).includes(d));
// conversions of a dtype converter: every pair of supported dtypes but the diagonal, minus the unticked ones (conv_off)
function effectiveConversions(sc) {
  const supported = supportedDtypes(), off = sc?.conv_off || {}, conv = {};
  for (const src of supported) {
    const dsts = supported.filter(dst => dst !== src && !(off[src] || []).includes(dst));
    if (dsts.length) conv[src] = dsts;
  }
  return conv;
}
// An earlier draft's values: one "parameter: {rule JSON}" per line
function legacyValueLines(text) {
  return Object.fromEntries(textLines(text).map(line => {
    const k = line.indexOf(":");
    return k < 0 ? [line, {generator: ""}] : [line.slice(0, k).trim(), parseJson(line.slice(k + 1).trim())];
  }));
}
// A master JSON's test.signal_chain block as the Signal chain tests fields (defaults shown blank)
function signalChainForm(block) {
  const b = block && typeof block === "object" ? block : {};
  const text = v => (v === undefined || v === null ? "" : String(v));
  const old = b.ranges ?? b.values;       // import accepts `values` as `ranges`
  const ranges = typeof old === "string" ? legacyValueLines(old)
    : old && typeof old === "object" ? JSON.parse(JSON.stringify(old)) : {};
  const asObject = v => (typeof v === "string" && v.trim() ? parseJson(v) : v);     // an earlier draft kept JSON text
  const conversions = asObject(b.conversions) && typeof asObject(b.conversions) === "object"
    ? JSON.parse(JSON.stringify(asObject(b.conversions))) : {};
  const ir = asObject(b.input_range) && typeof asObject(b.input_range) === "object" ? asObject(b.input_range) : {};
  // import accepts type / converter / spectrum fields as `category`
  const oldConv = b.converter === true ? "dtype" : b.converter === "dtype" || b.converter === "shape" ? b.converter : "";
  const oldRole = ["enter", "exit", "process"].includes(b.spectrum) ? b.spectrum : "";
  const oldType = b.type === "audio" ? "standard" : text(b.type);
  const category = text(b.category) === "audio" ? "standard" : text(b.category)
    || oldType || (oldConv ? `${oldConv}_converter` : oldRole ? "spectrum" : "standard");
  const declared = b.stateful === true || b.stateful === "true" || b.stateful === false || b.stateful === "false";
  return {
    category,
    spectrum_role: text(b.spectrum_role) || oldRole || "enter",
    ranges,
    stateful: b.stateful === true || b.stateful === "true" ? "true" : "false",
    stateful_manual: "stateful_manual" in b ? !!b.stateful_manual : declared,     // a declared value is the user's; an absent one follows the state buffers
    ...(b.conv_off && typeof b.conv_off === "object" ? {conv_off: JSON.parse(JSON.stringify(b.conv_off))} : {}),
    dru_offloaded: b.dru_offloaded === true || b.dru_offloaded === "true",
    max_channels: text(b.max_channels),
    internal: !!b.internal,
    conversions,
    // a form state's own range has `on`; a master JSON's has min / max / exclude_zero, and is restricted when present
    input_range: "on" in ir ? {on: !!ir.on, min: text(ir.min), max: text(ir.max), exclude_zero: !!ir.exclude_zero}
      : {on: Object.keys(ir).length > 0, min: text(ir.min), max: text(ir.max), exclude_zero: !!ir.exclude_zero},
  };
}

// The pyeval reference and the SDK cases, as the Operator Spec's pyeval / sdk_cases (null when left blank)
const textLines = v => String(v ?? "").split("\n").map(x => x.trim()).filter(Boolean);
const oneOrList = xs => (xs.length === 1 ? xs[0] : xs);
function pyevalIntake(pe) {
  const model = String(pe.model ?? "").trim();
  const args = Object.fromEntries(textLines(pe.args).map(line => {
    const k = line.indexOf(":");
    return k < 0 ? [line, ""] : [line.slice(0, k).trim(), line.slice(k + 1).trim()];
  }));
  if (!model && !Object.keys(args).length) return null;
  return {model, ...(Object.keys(args).length ? {args} : {})};
}
// A config value: a plain number stays a number, a [...] list a list; anything else is an expression
function configValue(text) {
  if (isNum(text)) return numOr(text);
  if (/^".*"$/.test(text)) { try { return JSON.parse(text); } catch (e) { /* plain text */ } }   // a number written as text: "1"
  if (text.startsWith("[")) { try { return JSON.parse(text); } catch (e) { /* an expression */ } }
  return text;
}
// The SDK's layout for a kernel's test data: <LIB>/TISP_<kernel>/ holds test_cases_list.csv and <kernel>.py
const sdkKernel = () => state.info.name.trim() || "myKernel";
// misc is the one library whose folders are lower case
const sdkFolder = () => state.info.library === "misc" ? "misc" : state.info.library.toUpperCase();
const defaultCaseTable = () => `test/TISP_idat_gen/${sdkFolder()}/TISP_${sdkKernel()}/test_cases_list.csv`;
function testPlaceholders() {
  const k = sdkKernel(), lib = sdkFolder();
  document.querySelector('[data-k="pyeval.model"]').placeholder = `${lib}.TISP_${k}.${k}.${k[0].toUpperCase()}${k.slice(1)}`;
  document.querySelector('[data-k="sdk_cases.csv"]').placeholder = defaultCaseTable();
}
// A collapsed Testing section opens when one of its fields has a value
function openFilledDetails() {
  document.querySelectorAll("#sec-test details").forEach(d => {
    if ([...d.querySelectorAll("[data-k]")].some(el => String(getPath(el.dataset.k) ?? "").trim())) d.open = true;
    const sc = state.signal_chain;
    const optionalUsed = (sc.category && sc.category !== "standard") || sc.stateful === "true" || sc.dru_offloaded || sc.internal || sc.input_range?.on || Object.keys(sc.conversions || {}).length;
    if (d.id === "sc-optional" && optionalUsed) d.open = true;
    if (d.id === "sc-box" && (Object.keys(sc.ranges || {}).length || optionalUsed)) d.open = true;
  });
}
function sdkCasesIntake(sc, csvDefault) {
  const cfg = textLines(sc.config);
  const fields = ["csv", "where"].map(k => String(sc[k] ?? "").trim());
  // import: the same field as the pyeval reference's (modules, comma-separated)
  const mods = String(sc.import ?? "").split(",").map(x => x.trim()).filter(Boolean);
  if (!cfg.length && !mods.length && fields.every(x => !x)) return null;
  const config = Object.fromEntries(cfg.map(line => {
    const k = line.indexOf(":");
    return k < 0 ? [line, ""] : [line.slice(0, k).trim(), configValue(line.slice(k + 1).trim())];
  }));
  const [csvIn, where] = fields;
  const csv = csvIn || csvDefault || "";
  return {csv,...(where ? {where} : {}), ...(mods.length ? {import: oneOrList(mods)} : {}), config};
}

function example() {
  const s = blank();
  Object.assign(s.info, {name: "myOperator", id: "100000", description: "Example: a per-channel filter with coefficients.",
    layouts: ["interleaved", "planar"], default_layout: "interleaved"});
  s.gui.group = "Filters";
  s.inputs = [Object.assign(newInput(), {dtypes: ["int32", "float32"]})];
  s.states = [Object.assign(newState(), {name: "history", rows: "1", cols: STREAM.channels})];
  updateStateFormulas(s.states[0]);
  s.scratch = {needed: "yes", size: `max(${STREAM.samples}, 256) * dtype_size`, description: ""};
  // Parameter names are the node's struct fields, as fir's filterSize and pCoeffs
  s.build = [Object.assign(newParam(), {name: "filterSize", display_name: "Number of Taps", type: "uint32_t", value: "64",
      gui_widget: "slider", tooltip: "Number of filter taps."}),
    Object.assign(newParam(), {name: "pCoeffs", display_name: "Filter Coefficients", type: "float", array: true,
      size: "filterSize", value: "0.5", gui_widget: "table", tooltip: "Filter coefficients."})];
  s.build[0].min = "1"; s.build[0].max = "512";
  s.runtime = [Object.assign(newParam(), {name: "gain", type: "float", value: "1.0", gui_widget: "slider",
    tooltip: "Output gain.", min: "0.0", max: "2.0"})];
  s.code.execute_code = "// Placeholder until the kernel is linked: copy the input to the output\n" +
    "for (size_t row = 0U; row < _in.height; row++) {\n" +
    "   (void) memcpy(static_cast<char *>(_out.pBuf) + (row * _out.pitchBytes),\n" +
    "                 static_cast<const char *>(_in.pBuf) + (row * _in.pitchBytes), _in.width * sizeof(T));\n}";
  s.libgen = {lib_files: {AM62D: "third_party/my_component/am62d/libmy_component.a",
    AM275: "third_party/my_component/am275/libmy_component.a"},
    header_paths: ["third_party/my_component/include"], host_build: "no", host_lib: "", host_lib_files: {}};
  return s;
}

let state = load() || blank();

function load() {
  try {
    // Older autosaves (another version) are not carried over: remove them
    for (let k = localStorage.length - 1; k >= 0; k--) {
      const key = localStorage.key(k);
      if (key && key.startsWith("custom-operator-intake-v") && key !== STORE) localStorage.removeItem(key);
    }
    const t = localStorage.getItem(STORE);
    return t ? migrate(JSON.parse(t)) : null;
  } catch (e) { return null; }
}
function persist() { try { localStorage.setItem(STORE, JSON.stringify(state)); } catch (e) { /* no storage */ } }
function migrate(s) {
  s.info.display_name ??= "";   // an earlier draft, saved before the Display name box
  s.bypass ??= false;            // an earlier draft, saved before the Bypass tick box
  s.bypass_description ??= "";
  s.inplace ??= false;           // an earlier draft, saved before the In-place tick box
  s.layout ??= {default: "1", tooltip: "", enum: "", suppress: false};
  s.template_output_only ??= false;
  if (s.shape_helpers) for (const k of ["computed", "allowed"]) if (!Array.isArray(s.shape_helpers[k])) s.shape_helpers[k] = [];   // an earlier draft kept text
  s.template_input ??= 0;
  if (Array.isArray(s.inputs) && s.inputs.length && !s.inputs.some(p => typeof p.dtype_source === "string")) {
    legacyDtypeSources(s.inputs, s.template_input);    // a draft saved before the per-input C++ type
  }
  for (const p of [...(s.build || []), ...(s.runtime || [])]) {
    if (String(p.allowed ?? "").trim()) {
      s.shape_helpers ??= {computed: [], allowed: []};       // an earlier draft limited an axis on its array: now an Allowed axes row
      const seen = new Set(s.shape_helpers.allowed.map(r => r.k));
      for (const r of axesRows(axesParse(p.allowed), true)) if (!seen.has(r.k)) s.shape_helpers.allowed.push(r);
    }
    delete p.allowed;
    p.shape_only ??= false; p.list_description ??= "";
    if (isStringType(p.type)) { p.type = "string"; p.precision = ""; }     // a draft saved with "const char*"
    for (const k of ["gui_columns", "gui_stage_configs", "gui_grouping", "gui_validate", "kernel_layout"]) p[k] ??= "";
  }
  for (const p of [...(s.build || []), ...(s.runtime || [])]) p.step ??= "";
  // An earlier draft kept values as text lines, or an imported test.signal_chain block as it was: show it in its fields
  if (s.signal_chain && typeof s.signal_chain === "object") s.signal_chain = signalChainForm(s.signal_chain);
  // Fill any field a saved or imported state lacks.
  const b = blank();
  for (const k of Object.keys(b)) {
    if (s[k] === undefined) s[k] = b[k];
    else if (!Array.isArray(b[k]) && typeof b[k] === "object") s[k] = Object.assign({}, b[k], s[k]);
  }
  // The generated multi-stream counts come first, before the config parameters the user adds
  s.build = [...s.build.filter(p => p.is_variadic_count), ...s.build.filter(p => !p.is_variadic_count)];
  for (const p of s.build) if (p.is_variadic_count && !String(p.display_name ?? "").trim()) p.display_name = COUNT_NAMES[p.is_variadic_count];
  for (const p of [...s.build, ...s.runtime]) {
    // Earlier drafts: "list" / "int_array" / "float_array" types and a list or array length.
    if (["list", "float_array", "int_array"].includes(p.type)) {
      p.array = true; p.type = p.type === "int_array" ? "int32_t" : "float";
    }
    p.type = {int: "int32_t", uint: "uint32_t"}[p.type] || p.type;
    if (p.size === undefined) p.size = p.array_length ?? p.list_length ?? "";
    delete p.array_length; delete p.list_length;
    p.array = !!p.array;
    delete p.field;          // a codegen value's field is its parameter name
    p.tooltip ??= ""; p.display_name ??= ""; p.choices ??= ""; p.min ??= ""; p.max ??= ""; p.cond ??= [];
    p.dtm ??= newDtm();
  }
  s.handle ??= {needed: "yes"};      // a draft saved before the Handle choice
  for (const p of [...s.inputs, ...s.outputs, ...s.states, s.scratch]) p.description ??= "";
  for (const st of s.states) {      // fromIntake / newState give every field; a draft of this version keeps them
    st.size ??= ""; st.alignment = String(st.alignment ?? "").trim() || SOC_ALIGNMENT;
    st.circular = !!st.circular; st.always_circular = !!st.always_circular; st.custom = !!st.custom;
    st.clear_on_reset = st.clear_on_reset !== false;
    st.circular_when = String(st.circular_when ?? "").trim() || CIRCULAR_WHEN;
    st.rows ??= "1"; st.cols ??= STREAM.samples;
  }
  s.signal_chain ??= {};
  s.signal_chain.category = String(s.signal_chain.category ?? "standard").trim() || "standard";
  s.signal_chain.stateful = s.signal_chain.stateful === true || s.signal_chain.stateful === "true" ? "true" : "false";
  s.signal_chain.stateful_manual = !!s.signal_chain.stateful_manual;
  s.signal_chain.dru_offloaded = s.signal_chain.dru_offloaded === true || s.signal_chain.dru_offloaded === "true";
  s.signal_chain.max_channels = s.signal_chain.max_channels !== undefined && s.signal_chain.max_channels !== null
    ? String(s.signal_chain.max_channels) : "";
  for (const p of s.inputs) {
    p.variadic = !!p.variadic;
    if (p.max_channels !== undefined && p.max_channels !== null && String(p.max_channels).trim() !== "") {
      if (!s.signal_chain.max_channels) s.signal_chain.max_channels = String(p.max_channels).trim();
    }
    delete p.max_channels;
    // An earlier draft's "every stream has the same channels" tick box.
    if (p.stream_axis === undefined) p.stream_axis = p.variadic && !p.shared_channels ? "channels" : "";
    delete p.shared_channels;
  }
  for (const p of s.outputs) { p.variadic = !!p.variadic; p.split_axis ??= "channels"; }
  if (s.inputs.length === 1 && s.inputs[0].variadic && s.outputs.length === 1 && s.outputs[0].same_as_input) {
    sameAsInputOff(s.outputs[0], s.inputs[0]);      // a variadic input: the output has its own axes
  }
  if (s.outputs.length > 1 && s.outputs.some(o => o.variadic)) s.outputs = s.outputs.slice(0, 1);   // a variadic output is the only one
  // Earlier specs stored lib_files / host_lib_files as {device: "path"} and header_path as one string: wrap to arrays.
  for (const key of ["lib_files", "host_lib_files"]) {
    const map = s.libgen?.[key];
    for (const d of Object.keys(map && typeof map === "object" ? map : {})) if (typeof map[d] === "string") map[d] = [map[d]];
  }
  if (s.libgen && !Array.isArray(s.libgen.header_paths)) {
    const hp = s.libgen.header_path ?? s.libgen.header_paths ?? "";
    s.libgen.header_paths = typeof hp === "string" && hp ? [hp] : [];
    delete s.libgen.header_path;
  }
  s.code.uses = (s.code.uses || []).filter(u => !CODE_LIBS.length || CODE_LIBS.includes(u));
  s.code.includes ??= "";
  delete s.code.set_params_code;    // whole-body setParams / getParams code is no longer taken
  delete s.code.get_params_code;
  s.code.apply_params_code ??= "";
  delete s.info.component_type;
  const dtypeName = d => ({int32_t: "int32", float: "float32"}[d] || d);
  for (const p of s.inputs) {
    // Earlier drafts: a typical count plus a variable/fixed mode per axis.
    for (const [k, dflt] of [["channels", STREAM.channels], ["block_size", STREAM.samples]]) {
      const mode = p[k + "_mode"];
      if (mode !== undefined) p[k] = mode === "fixed" && isFixed(p[k]) ? String(p[k]) : dflt;
      delete p[k + "_mode"];
      if (p[k + "_fixed"] === undefined) {
        if (!String(p[k] ?? "").trim()) p[k] = dflt;
        p[k + "_fixed"] = isFixed(p[k]);
      }
    }
    p.dtypes = (p.dtypes || []).map(dtypeName).filter(d => DTYPES.includes(d));
    delete p.label;
    // the untouched seed of a new input is a default too (a later input's axes may have changed since it was saved)
    const isStdInSize = sameText(p.size_formula, helperInSizeFormula(p)) || sameText(p.size_formula, newInput().size_formula);
    const isStdInPitch = sameText(p.pitch_formula, helperInPitchFormula(p))
      || isOldDefaultPitch(p.pitch_formula, p.block_size);
    if (p.size_formula === undefined || p.size_formula === null || p.size_formula === "undefined") {
      p.size_formula = "";
      p.size_formula_custom = false;
    } else {
      p.size_formula_custom = !!String(p.size_formula).trim() && !isStdInSize;
    }
    if (p.pitch_formula === undefined || p.pitch_formula === null || p.pitch_formula === "undefined") {
      p.pitch_formula = "";
      p.pitch_formula_custom = false;
    } else {
      p.pitch_formula_custom = !!String(p.pitch_formula).trim() && !isStdInPitch;
    }
    if (!p.size_formula_custom) p.size_formula = helperInSizeFormula(p);
    if (!p.pitch_formula_custom) p.pitch_formula = helperInPitchFormula(p);
  }
  for (const [idx, o] of s.outputs.entries()) {
    delete o.dtypes;               // an output's data type is its relation now (same, or a parameter)
    Object.assign(o, {...newOutputDtype(), ...Object.fromEntries(Object.entries(o).filter(([k]) => k.startsWith("dtype_")))});
    if (typeof o.dtype_choices !== "string") o.dtype_choices = dtypeChoicesText(o.dtype_choices);
    delete o.label;
    if (o.same_as_input === undefined) {
      const same = v => ["", "same"].includes(String(v ?? "").trim());
      o.same_as_input = same(o.channels) && same(o.block_size);
    }
    for (const k of ["channels", "block_size"]) o[k + "_fixed"] ??= isFixed(o[k]);
    const outSrc = o.same_as_input ? refInput(o, s.inputs) : o;
    const outCh = outSrc ? outSrc.channels : o.channels;
    const outSmp = outSrc ? outSrc.block_size : o.block_size;
    const isStdOutSize = sameText(o.size_formula, helperOutSizeFormula(idx, o, refInput(o, s.inputs)));
    const isStdOutPitch = sameText(o.pitch_formula, helperOutPitchFormula(idx, o, refInput(o, s.inputs)))
      || isOldDefaultPitch(o.pitch_formula, outSmp, outElem(o)) || isOldDefaultPitch(o.pitch_formula, o.block_size, outElem(o));
    if (o.size_formula === undefined || o.size_formula === null || o.size_formula === "undefined") {
      o.size_formula = "";
      o.size_formula_custom = false;
    } else {
      o.size_formula_custom = !!String(o.size_formula).trim() && !isStdOutSize;
    }
    if (o.pitch_formula === undefined || o.pitch_formula === null || o.pitch_formula === "undefined") {
      o.pitch_formula = "";
      o.pitch_formula_custom = false;
    } else {
      o.pitch_formula_custom = !!String(o.pitch_formula).trim() && !isStdOutPitch;
    }
    if (!o.size_formula_custom) o.size_formula = helperOutSizeFormula(idx, o, refInput(o, s.inputs));
    if (!o.pitch_formula_custom) o.pitch_formula = helperOutPitchFormula(idx, o, refInput(o, s.inputs));
  }
  return s;
}

// ---------- paths ----------
function getPath(path) { return path.split(".").reduce((o, k) => (o == null ? o : o[k]), state); }
function setPath(path, v) {
  const keys = path.split("."); let o = state;
  for (const k of keys.slice(0, -1)) o = o[k];
  o[keys[keys.length - 1]] = v;
}

const esc = s => (s == null ? "" : String(s)).replace(/[&<>"]/g, c => ({"&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;"}[c]));
const opt = (v, cur, label) => `<option value="${esc(v)}"${v === cur ? " selected" : ""}>${esc(label ?? v)}</option>`;
const txt = (k, v, ph = "") => `<input type="text" data-k="${k}" value="${esc(v ?? "")}" placeholder="${esc(ph ?? "")}">`;
const txtRo = (k, v, ph = "") => `<input type="text" data-k="${k}" value="${esc(v ?? "")}" placeholder="${esc(ph ?? "")}" readonly>`;

// ---------- includes: the node .cpp's, the generated default until edited ----------
// The .cpp's includes when Includes is left empty: the server's default for the operator's name and libraries
const includesDefault = () => derived.defaultIncludes || "";
function renderIncludes() {
  const box = document.getElementById("includes");
  if (document.activeElement !== box) box.value = state.code.includes || includesDefault();
  document.getElementById("includes-reset").classList.toggle("hidden", !state.code.includes);
}

// ---------- rendering ----------
// The code boxes' faded examples. An SDK library node calls its kernel through _handle (AUDIOLIB_..._init / _exec /
// _set), as does a node whose code calls such a library (code.uses). A library with the "handle_choice" feature (custom)
// calls its own kernel: through _handle when Handle is Yes, else on the node's buffers alone
const CODE_BOXES = ["construction_code", "execute_code", "apply_params_code"];
const SDK_CODE_EXAMPLES = Object.fromEntries(CODE_BOXES.map(k => [k, document.querySelector(`[data-k="code.${k}"]`).placeholder]));
const HANDLE_CODE_EXAMPLES = {
  construction_code: '_handle = make_unique_handle<char>(myKernel_getHandleSize());\nif (!_handle) {\n   errorCtx.setMemoryError("MyNode constructor", "failed to allocate the handle");\n} else {\n   myKernel_init(_handle.get(), ...);\n}',
  execute_code: "myKernel_exec(_handle.get(), _in.pBuf, _out.pBuf);",
  apply_params_code: "myKernel_set(_handle.get(), ...);",
};
const PLAIN_CODE_EXAMPLES = {
  construction_code: "",
  execute_code: "myKernel(_in.pBuf, _out.pBuf, ...);",
  apply_params_code: "",
};
function codePlaceholders() {
  const box = k => document.querySelector(`[data-k="code.${k}"]`);
  const examples = !feature("handle_choice") || (state.code.uses || []).length ? SDK_CODE_EXAMPLES
    : hasHandle() ? HANDLE_CODE_EXAMPLES : PLAIN_CODE_EXAMPLES;
  CODE_BOXES.forEach(k => { box(k).placeholder = examples[k]; });
}

// The node's own libraries (feature third_party_libs): the library files per device, the include paths, and host build
function renderLibraryFiles() {
  if (!feature("third_party_libs")) return;
  const g = state.libgen, devs = state.info.devices.length ? state.info.devices : DEVICES;
  const renderLibList = (containerId, stateKey, label, placeholder) => {
    document.getElementById(containerId).innerHTML = devs.map(d => {
      const arr = (Array.isArray(g[stateKey]?.[d]) ? g[stateKey][d] : [g[stateKey]?.[d] ?? ""]).filter((v, idx, a) => a.length === 1 || v !== "" || idx === a.length - 1);
      const rows = arr.map((v, idx) => `<div class="lib-row" data-lib-key="${stateKey}.${d}" data-lib-idx="${idx}">
        <input type="text" class="lib-input" value="${esc(v)}" placeholder="${esc(placeholder(d))}">
        ${arr.length > 1 ? `<button type="button" class="small lib-remove" data-lib-key="${stateKey}.${d}" data-lib-idx="${idx}">Remove</button>` : ""}
      </div>`).join("");
      return `<div class="f wide lib-group"><span>${label} (${d})</span><div class="lib-list" data-lib-key="${stateKey}.${d}">${rows}</div>
        <button type="button" class="small lib-add" data-lib-key="${stateKey}.${d}">+ Add library</button></div>`;
    }).join("");
  };
  renderLibList("libfiles", "lib_files", "Library file", d => `third_party/my_component/${d.toLowerCase()}/libmy_component.a`);
  const paths = Array.isArray(g.header_paths) && g.header_paths.length ? g.header_paths : [""];
  document.getElementById("header-paths").innerHTML = paths.map((v, idx) => `<div class="lib-row" data-lib-key="header_paths" data-lib-idx="${idx}">
      <input type="text" class="lib-input" value="${esc(v)}" placeholder="third_party/my_component/include">
      ${paths.length > 1 ? `<button type="button" class="small lib-remove" data-lib-key="header_paths" data-lib-idx="${idx}">Remove</button>` : ""}
    </div>`).join("");
  const host = document.getElementById("host-libfiles");
  host.classList.toggle("hidden", g.host_build !== "yes");
  if (g.host_build === "yes") {
    renderLibList("host-libfiles", "host_lib_files", "Host library file", d => `third_party/my_component/host/${d.toLowerCase()}/libmy_component.a`);
  } else {
    host.innerHTML = "";
  }
}
// In place: one input and one output of the same shape and type, no scratch, no bypass, no output buffer formulas.
// The output is the input buffer, so the form fixes what the operator checks (spec/model.py check_problems).
function enforceInplace() {
  if (!state.inplace) return;
  state.inputs.length = Math.min(state.inputs.length, 1);
  state.outputs.length = Math.min(state.outputs.length, 1);
  if (!state.inputs.length) state.inputs.push(newInput());
  if (!state.outputs.length) state.outputs.push(newOutput());
  const [inp, out] = [state.inputs[0], state.outputs[0]];
  inp.variadic = false;
  Object.assign(out, {variadic: false, same_as_input: true, dtype_relation: "same", size_formula: "", pitch_formula: "",
    size_formula_custom: false, pitch_formula_custom: false});
  delete out.dtype_input;
  state.scratch = {needed: "no", size: "", description: ""};
  state.bypass = false;
}
function syncInplaceUi() {
  const on = !!state.inplace;
  for (const id of ["add-input", "add-output"]) document.getElementById(id).classList.toggle("hidden", on || (id === "add-input" ? varIn() : varOut()));
  document.getElementById("inplace-note").classList.toggle("hidden", !on);
  // The output is the input's buffer: every output control is fixed but its description
  if (on) document.querySelectorAll("#outputs input, #outputs select, #outputs button").forEach(el => {
    if (!String(el.dataset.k ?? "").endsWith(".description")) el.disabled = true;
  });
  document.getElementById("sec-scratch").classList.toggle("hidden", on);
}
function render() {
  enforceLibrary(state);
  enforceInplace();
  document.getElementById("gui-group-fixed").value = LIBRARY_GROUPS[state.info.library] || "";
  applyFeatures();
  syncCircularMode();
  renderAxes();
  document.querySelectorAll("[data-k]").forEach(el => {
    if (el.closest("#inputs,#outputs,#states,#build,#runtime,#dtype-row")) return;
    el.value = getPath(el.dataset.k) ?? "";
  });
  document.querySelectorAll("[data-bool]").forEach(el => {
    if (el.closest("#inputs,#outputs,#states,#build,#runtime,#dtype-row")) return;
    el.checked = !!getPath(el.dataset.bool);
  });
  const fftBox = document.getElementById("uses-fft");
  if (fftBox) { const fl = state.info.library === "fftlib"; fftBox.checked = fl || !!state.info.uses_fft; fftBox.disabled = fl;
    fftBox.closest(".grid").classList.toggle("hidden", !feature("uses_fft")); }
  const handleBox = document.getElementById("handle-needed");
  handleBox.disabled = handleFixed();
  handleBox.value = hasHandle() ? "yes" : "no";
  handleBox.title = feature("handle_choice") && handleFixed() ? "The node's code calls a library (code.uses), so it has a handle" : "";
  const customGroup = newGroup || !GUI_GROUPS.includes(state.gui.group);
  if (state.info.doc_path || state.gui.icon_widget || (state.gui.shape_widget ?? "square") !== "square") document.getElementById("info-more").open = true;
  document.getElementById("gui-group").value = customGroup ? NEW_GROUP : state.gui.group;
  document.getElementById("gui-group-new").classList.toggle("hidden", !customGroup || !feature("category_choice"));
  const i = state.info;
  document.getElementById("layouts").innerHTML = LAYOUTS.map(l =>
    `<label><input type="checkbox" data-list="info.layouts" value="${l}"${i.layouts.includes(l) ? " checked" : ""}> ${l}</label>`).join("");
  document.getElementById("devices").innerHTML = poolHtml("info.devices", DEVICES, i.devices);

  renderInputs();
  renderOutputs();

  document.getElementById("states").innerHTML = state.states.length ? state.states.map((s, n) => `
    <div class="row"><div class="row-head"><span class="num">State ${n + 1}</span><span class="spacer"></span>
      ${s.custom || !featureOrUsed("circular_state", s.circular) ? "" : `<button type="button" class="small${s.circular ? " active" : ""}" data-circular-btn="${n}" title="Toggle circular buffer (ring buffer using C7x streaming-engine circular addressing)">Circular buffer</button>`}
      ${s.circular && !s.custom ? `<label class="chk" title="Unticked: circular when ${esc(s.circular_when || CIRCULAR_WHEN)} (the config parameter ${CIRCULAR_MODE} is added). Ticked: always circular."><input type="checkbox" data-bool="states.${n}.always_circular"${s.always_circular ? " checked" : ""}> Always circular</label>` : ""}
      ${featureOrUsed("state_keep_values", s.clear_on_reset === false) ? `<label class="chk" title="Ticked: history (a delay line, a filter state), zeroed on reset (cleanInternalBuffers) and when bypass is switched off. Unticked: a buffer the kernel computes (balanceFader's gains, written by its set call), which keeps its values"><input type="checkbox" data-bool="states.${n}.clear_on_reset"${s.clear_on_reset !== false ? " checked" : ""}> Cleared on reset</label>` : ""}
      <label class="chk" title="Write Size and Alignment yourself (a padded row, a condition of your own); unticked, they are generated from the dimensions and the circular choice"><input type="checkbox" data-bool="states.${n}.custom"${s.custom ? " checked" : ""}> Custom formulas</label>
      <button class="small" data-del="states.${n}">Remove</button></div>
    <div class="grid">
      <label class="f"><span>Name <b>*</b></span>${txt(`states.${n}.name`, s.name, "history")}</label>
      <label class="f" title="Height: the number of rows (e.g. channels), 1 for 1D"><span>Height</span>${txt(`states.${n}.rows`, s.rows ?? "1", STREAM.channels)}</label>
      <label class="f" title="Width: the elements per row (e.g. samples)"><span>Width</span>${txt(`states.${n}.cols`, s.cols ?? STREAM.samples, STREAM.samples)}</label>
      <label class="f wide"><span>Description</span>${txt(`states.${n}.description`, s.description, "Per-channel delay line")}</label>
      ${s.custom ? `
      <label class="f wide" title="rows * row length * dtype_size: the node gets the state as that many rows"><span>Size formula (bytes) <b>*</b></span>${txt(`states.${n}.size`, s.size, `${STREAM.channels} * ${STREAM.samples} * dtype_size`)}</label>
      <label class="f wide" title="soc_alignment (the SoC's), or a number or formula when the state needs more"><span>Alignment (bytes)</span>${txt(`states.${n}.alignment`, String(s.alignment ?? "").trim() || SOC_ALIGNMENT, SOC_ALIGNMENT)}</label>` : `
      <label class="f wide" title="Populated automatically from Height, Width and Circular buffer"><span>Size formula (bytes) <b>*</b></span>${txtRo(`states.${n}.size`, s.size, "rows * cols * dtype_size")}</label>
      <label class="f wide" title="Populated automatically (soc_alignment or circular block alignment)"><span>Alignment (bytes)</span>${txtRo(`states.${n}.alignment`, String(s.alignment ?? "").trim() || SOC_ALIGNMENT, SOC_ALIGNMENT)}</label>`}
    </div></div>`).join("") : `<p class="empty">No state.</p>`;

  for (const kind of ["build", "runtime"]) {
    for (const p of state[kind]) {
      if (!isArrayType(p.type)) p.array = false;
      if (dtmActive(p)) { dtmPrefill(p); dtmSyncType(p); }
      if (p.codegen) p.array = false;     // codegen sets one value
      if (p.type === "bool" && !p.codegen) {
        if (!["true", "false"].includes(String(p.value))) p.value = ["1", "true"].includes(String(p.value).trim()) ? "true" : "false";
      }
      if (p.gui_widget === "textbox" || p.gui_widget === "number") p.gui_widget = "text_input";
      if (!p.gui_widget) {
        p.gui_widget = isArray(p) ? "table" : p.type === "bool" ? "dropdown" : "text_input";
      }
      if (!widgetsFor(p).includes(p.gui_widget)) p.gui_widget = widgetsFor(p)[0];
    }
    // The generated parameters come first: Bypass is runtime parameter 1 (ID 0) when ticked, and the
    // multi-stream counts (first in state.build) are followed by the output stream list
    const counts = kind === "build" ? state.build.filter(p => p.is_variadic_count).length : 0;
    const rowNum = n => n + 1 + (kind === "runtime" && state.bypass ? 1 : 0) + (n >= counts && streamListShown() ? 1 : 0) + (n >= counts && layoutRequired() ? 1 : 0);
    const rows = state[kind].map((p, n) => (p.is_variadic_count
      ? html => lockRow(html, [`${kind}.${n}.display_name`, `${kind}.${n}.name`]) : html => html)(`
      <div class="row"><div class="row-head">${paramHead(rowNum(n), kind === "runtime" ? runtimeId(n) : null)}
        ${p.is_variadic_count ? badge(`Multi-port ${p.is_variadic_count === "inputs" ? "input" : "output"} count`) : ""}
        ${p.circular_mode ? badge("Circular buffer mode") : ""}
        <span class="spacer"></span>${p.is_variadic_count ? "" : `<button class="small" data-del="${kind}.${n}">Remove</button>`}</div>
      <div class="grid">
        <label class="f" title="Shown in the GUI: the master JSON name (default: the parameter name${p.codegen ? " in Title Case" : ""})"><span>Name</span>${txt(`${kind}.${n}.display_name`, p.display_name,
          p.codegen ? titleCaseName(p.name) : String(p.name ?? "").trim() || (kind === "build" ? "Number of Taps" : "Gain"))}</label>
        <label class="f" title="The TISP struct field it sets, as in the node's ${kind === "build" ? "Config" : "TunableParams"} (fir's filterSize, pCoeffs): the master JSON parameter_name, used in formulas and signal chains"><span>Parameter name <b>*</b></span>${txt(`${kind}.${n}.name`, p.name, kind === "build" ? "filterSize" : "pGains")}</label>
        ${p.codegen ? "" : `<label class="f"><span>GUI widget</span><select data-k="${kind}.${n}.gui_widget">
          ${widgetsFor(p).map(w => opt(w, p.gui_widget, w)).join("")}</select></label>`}
        ${dtmEligible(p) ? `<label class="f" title="Fixed: the Data Type below (a fixed type, or Same as Input k / Output k). From parameter: the data type is looked up in a table by another parameter's value"><span>Dtype source</span><select data-k="${kind}.${n}.dtm.src" data-s="1">
          ${opt("fixed", p.dtm.src, "Fixed")}${opt("param", p.dtm.src, "From parameter")}</select></label>` : ""}
        ${isFilePicker(p) || dtmActive(p) ? "" : `<label class="f" title="A fixed C++ type, or Same as Input k (T<k>) / Same as Output k (TOut<k>): a scalar, or an array's elements, then take that port's data type. Config and TunableParams are templated over the template types their fields use: T alone, else the node's full list"><span>Data Type</span><select data-k="${kind}.${n}.type" data-s="1"${p.is_variadic_count ? " disabled" : ""}>
          ${arrayParamTypes(p.type, kind).map(([v, l, alias]) => opt(v, alias ? null : p.type, l)).join("")}</select></label>`}
        ${dtmActive(p) ? dtmRowsHtml(kind, n, p) : ""}
        <label class="f" title="Scalar value: one value (construction_constants; at runtime also tunable). Array value: a coefficient array (embedded_params). Constant value: config only, codegen sets the Config field from its value alone, a literal or a formula, with no Relay argument or GUI (codegen_params, as fir's enableMMA or coeffPitchBytes)"><span>Parameter kind</span>
          <select data-kind="${kind}.${n}"${p.is_variadic_count ? " disabled" : ""}>
          ${opt("scalar", paramKind(p), "Scalar value")}
          ${isArrayType(p.type) || p.array ? opt("array", paramKind(p), "Array value") : ""}
          ${(kind === "build" && !isStringType(p.type)) || p.codegen ? opt("constant", paramKind(p), "Constant value") : ""}</select></label>
        ${isArray(p) ? `<label class="f" title="Element count, or the axes comma separated (num_coeff_channels, filterSize). An axis name nothing else defines is the array's own: read from its tensor's shape and passed to the node."><span>Size (elements) <b>*</b></span>${txt(`${kind}.${n}.size`, p.size, "num_channels")}</label>` : ""}
        ${p.codegen ? `<label class="f wide" title="A number, true / false, or a formula over the formula names, config parameters, axis names and <array>_size / <array>_ndim"><span>Value <b>*</b></span>${txt(`${kind}.${n}.value`, p.value,
          p.type === "bool" ? `false  or  num_coeff_channels == ${STREAM.channels}` : "0  or  filterSize * dtype_size")}</label>`
        : isFilePicker(p) ? `<label class="f wide" title="Optional: the values used until a .csv file is loaded. Blank: 0."><span>Default values</span>${txt(`${kind}.${n}.value`, p.value, "blank: 0")}</label>` : p.type === "bool" ? `<label class="f"><span>Default value <b>*</b></span><select data-k="${kind}.${n}.value">
          ${opt("false", String(p.value))}${opt("true", String(p.value))}</select></label>`
        : `<label class="f"><span>${isArray(p) ? "Default values" : "Default value"} <b>*</b></span>${txt(`${kind}.${n}.value`, p.value,
          isArray(p) ? (isFloatOrTpl(p) ? "0.5  or  1.0, 0.5, 0.25" : "1  or  1, 2, 3") : isStringType(p.type) ? "text" : isFloatOrTpl(p) ? "0.0" : "0")}</label>`}
        ${hasRange(p) ? `<label class="f"><span>Min</span>${txt(`${kind}.${n}.min`, p.min, "none")}</label>
        <label class="f"><span>Max</span>${txt(`${kind}.${n}.max`, p.max, "none")}</label>` : ""}
        ${STEP_WIDGETS.includes(p.gui_widget) && !p.codegen ? `<label class="f"><span>Step</span>${txt(`${kind}.${n}.step`, p.step, isFloatOrTpl(p) ? "e.g. 0.1" : "e.g. 1")}</label>` : ""}
        ${p.gui_widget === "xy_pad" && !p.codegen ? `<label class="f"><span>XY pad name</span>${txt(`${kind}.${n}.xy_pad`, p.xy_pad, "pad name")}</label>
        <label class="f"><span>XY axis</span><select data-k="${kind}.${n}.xy_axis">${opt("x", p.xy_axis || "x")}${opt("y", p.xy_axis || "x")}</select></label>
        <label class="f"><span>Label, min end</span>${txt(`${kind}.${n}.xy_labels.0`, (p.xy_labels || [])[0], "e.g. Low")}</label>
        <label class="f"><span>Label, max end</span>${txt(`${kind}.${n}.xy_labels.1`, (p.xy_labels || [])[1], "e.g. High")}</label>
        ${(p.xy_axis || "x") === "x" ? `<label class="chk"><input type="checkbox" data-bool="${kind}.${n}.xy_corners"${p.xy_corners ? " checked" : ""}> Corners</label>` : ""}` : ""}
        ${p.gui_widget === "polar_pad" && !p.codegen ? `<label class="f wide"><span>Polar targets</span>${txt(`${kind}.${n}.polar_targets`, p.polar_targets, "C=0, FL=-30, FR=30")}</label>` : ""}
        ${hasChoices(p) ? `<label class="f wide"><span>Enum / Choices${p.type === "bool" ? "" : " <b>*</b>"}</span>${txt(`${kind}.${n}.choices`, p.choices,
          p.type === "bool" ? "0=false, 1=true" : "0=Off, 1=Soft, 2=Hard")}</label>` : ""}
        ${isFilePicker(p) ? `<label class="f"><span>File type</span>${txt(`${kind}.${n}.file_type`, p.file_type || "csv", "csv")}</label>
        <label class="f wide"><span>Placeholder</span>${txt(`${kind}.${n}.placeholder`, p.placeholder, `Upload ${p.name || "pCoeffs"} as a .csv file`)}</label>` : ""}
        ${p.gui_widget === "table" && !p.codegen ? `<label class="f wide" title="Column headings of the table, comma separated"><span>Table columns</span>${txt(`${kind}.${n}.gui_columns`, p.gui_columns, "Gain, Freq, Q")}</label>` : ""}
        <div class="wide" data-cd-box="${kind}.${n}">${cdHtml(kind, n, p)}</div>
        <label class="f wide"><span>${p.codegen ? "Description" : "Tooltip"}</span>${txt(`${kind}.${n}.tooltip`, p.tooltip, "What the parameter does (the GUI tooltip). Blank: the name.")}</label>
        ${(() => { const showV = !p.codegen, showS = kind === "build" && !p.codegen && !isArray(p) && !p.is_variadic_count, showG = isArray(p) && !p.codegen,
            showP = PRECISION_WIDGETS.includes(p.gui_widget) && !p.codegen && isFloatOrTpl(p);   // decimal places: float values only   // optional: GUI decimal places
          if (!showV && !showS && !showG && !showP) return "";
          const key = `${kind}.${n}`, filled = k => String(p[k] ?? "").trim(),
            used = (showP && filled("precision")) || (showV && filled("gui_validate")) || (showS && p.shape_only) || (showG && (filled("gui_stage_configs") || filled("gui_grouping") || filled("kernel_layout") || filled("allowed")));
          return `<details class="more wide" data-more="${key}"${used || openMore.has(key) ? " open" : ""}><summary>More options</summary><div class="grid">${showP ? `<label class="f" title="Decimal places the GUI shows (a whole number). Leave blank for the default."><span>Precision</span>${txt(`${kind}.${n}.precision`, p.precision, "e.g. 2")}</label>` : ""}${showV ? `<label class="f wide" title="GUI-side checks on entered values: a JSON list of objects, each with constraints and a message"><span>Validation rules</span>${txt(`${kind}.${n}.gui_validate`, p.gui_validate, "[{...}]")}</label>` : ""}${showG ? `<label class="f wide" title="DSPZeno GUI hint: per-stage controls above the table, a list of objects (cascade_biquad)"><span>Stage configs (JSON)</span>${txt(`${kind}.${n}.gui_stage_configs`, p.gui_stage_configs, "[{...}]")}</label><label class="f wide" title="DSPZeno GUI hint: group headings, an object"><span>Grouping (JSON)</span>${txt(`${kind}.${n}.gui_grouping`, p.gui_grouping, "{...}")}</label><label class="f" title="The rewrite (KERNEL_COEFF_LAYOUTS) that turns the array a signal chain supplies into the layout the kernel reads. none: read as given."><span>Kernel layout</span><select data-k="${kind}.${n}.kernel_layout">${kernelLayoutOptions(p.kernel_layout)}</select></label>` : ""}${showS ? `<label class="chk" title="The value only shapes the streams (an output's channel count, an array's axis): the node's Config has no field for it"><input type="checkbox" data-bool="${kind}.${n}.shape_only"${p.shape_only ? " checked" : ""}> Shape only (no Config field)</label>` : ""}</div></details>`; })()}
        ${p.is_variadic_count === "outputs" ? `<label class="f wide" title="Tooltip of the stream list that sets the count (out_channels_list). Blank: the standard text."><span>Stream list tooltip</span>${txt(`${kind}.${n}.list_description`, p.list_description, "standard text")}</label>` : ""}
      </div></div>`));
    if (kind === "build") rows.splice(counts, 0, streamListRows(), layoutRows());
    document.getElementById(kind).innerHTML = rows.join("").trim() ? rows.join("")
      : `<p class="empty">No ${kind === "build" ? "config" : state.bypass ? "other runtime" : "runtime"} parameters.</p>`;
  }

  const box = document.querySelector('[data-bool="bypass"]');
  box.checked = !!state.bypass;
  box.disabled = !state.bypass && !bypassPossible();
  document.getElementById("bypass-box").title = bypassPossible() ? "Add bypassMode as runtime parameter ID 0"
    : "Bypass needs one input and one output with Same shape as Input 1 ticked";
  document.getElementById("bypass-row").innerHTML = state.bypass ? `
    <div class="row"><div class="row-head">${paramHead(1, 0)}${badge("Bypass")}</div>
    <div class="grid">
      ${roField("Name", "Bypass Mode")}${roField("Parameter name", "bypassMode")}
      <label class="f"><span>GUI widget</span><select disabled><option selected>dropdown</option></select></label>
      ${roField("Type", "uint32_t")}${roField("Kind", "Scalar value")}${roField("Default value", "0")}
      ${roField("Choices", "0=Normal, 1=Bypass", true)}
      <label class="f wide" title="The tooltip of bypassMode. Blank: the standard text."><span>Tooltip</span>${txt("bypass_description", state.bypass_description, "Bypass mode: 0 applies processing, 1 copies input to output.")}</label>
    </div></div>` : "";
  document.getElementById("dtype-row").innerHTML = dtypeParamRows();

  renderLibraryFiles();
  renderIncludes();
  syncInplaceUi();
  document.getElementById("scratch-size").classList.toggle("hidden", state.scratch.needed !== "yes");
  document.getElementById("scratch-desc").classList.toggle("hidden", state.scratch.needed !== "yes");
  openFilledDetails();
  renderValueRules();
  renderConversions();
  syncConversions();
  // Apply runtime parameters: only with runtime parameters to apply (bypass stays in the node)
  document.getElementById("apply-params-box").classList.toggle("hidden", !state.runtime.length);
  codePlaceholders();
  refresh();
}

// An editable axis: a name, a formula (outputs) or, with Fixed ticked, a number.
// The format the dimension boxes are shown in (a view only: the intake keeps channels / block_size). Interleaved stores
// a port as [samples, channels], planar as [channels, samples]: Height (rows) and Width (row length) are dim0 and dim1 of that format.
// With one supported format the boxes follow it; with both, the dropdown picks (default: the first ticked).
const viewLayout = () => {
  const ls = state.info.layouts || [];
  if (ls.length === 1) return ls[0];
  return ls.includes(state.info.view_layout) ? state.info.view_layout : ls[0] || "interleaved";
};
const dimOrder = () => (viewLayout() === "interleaved" ? ["block_size", "channels"] : ["channels", "block_size"]);
const DIM_LABEL = ["Height", "Width"];   // dim0 (rows) and dim1 (the row length the pitch is built from)
const STREAM_OF = {channels: "channels", block_size: "samples"};   // a port field's multi-stream axis key
// Beside a port's dimension boxes: the format their order follows, as grey text for one supported format, or a
// dropdown that swaps the boxes when both are supported
const layoutSelect = () => {
  const title = "The dimensions in this format's order: interleaved [samples, channels], planar [channels, samples]";
  return (state.info.layouts || []).length > 1 ? `
      <label class="f lay-sel" title="${title}"><span>&nbsp;</span>
        <select data-k="info.view_layout">${opt("interleaved", viewLayout())}${opt("planar", viewLayout())}</select></label>` : `
      <div class="f lay-sel" title="${title}"><span>&nbsp;</span><span class="lay">${viewLayout()}</span></div>`;
};

// The layout select is always usable (it only swaps which axis Height / Width show); its "fixed" choice (the same
// [Height, Width] in both layouts) is offered only with Custom shape, or when the port already is fixed.
const portLayoutSelect = (side, p, n, dimsOverride = null, custom = true) => {
  const layouts = (state.info.layouts || []).length ? state.info.layouts : [viewLayout()];
  const cur = (dimsOverride ?? p.dims) ? "fixed" : viewLayout();
  const fixedOpt = custom || cur === "fixed" ? opt("fixed", cur) : "";
  const title = "interleaved [samples, channels], planar [channels, samples], or fixed (same [Height, Width] in both layouts)";
  return `
      <label class="f lay-sel" title="${title}"><span>&nbsp;</span>
        <select data-port-layout="${side}.${n}">${layouts.map(l => opt(l, cur)).join("")}${fixedOpt}</select></label>`;
};

// ---------- custom shape ----------
// A port's axes follow the stream unless it ticks "Custom shape": an input is [stream samples, stream channels] (the names of
// GET /api/info streamAxes), an output is the same shape as Input 1 (same_as_input). Custom shows the Height / Width boxes
// (and, for an output, Same shape as Input k). The box is a view of the fields (the Operator Spec and master JSON do not hold
// it): an import or an old draft is detected, OFF when the axes are those defaults, else ON. A multi-port port is always custom.
const isStreamAxes = p => !p.dims && String(p.block_size ?? "").trim() === STREAM.samples && String(p.channels ?? "").trim() === STREAM.channels
  && !p.block_size_fixed && !p.channels_fixed;
function detectCustomShape(side, p, n) {
  if (formulaCustom(p)) return true;          // its own Buffer size / Row pitch: kept, so the port is custom
  if (side === "inputs") return !isStreamAxes(p);
  if (p.same_as_input) return refInputIdx(p) !== 0 || !!p.dims;
  const in0 = state.inputs[0];
  const same = k => String(p[k] ?? "").trim() === String(in0?.[k] ?? "").trim() && !!p[k + "_fixed"] === !!in0?.[k + "_fixed"];
  return !(in0 && !p.dims && !in0.dims && String(p.channels ?? "").trim() && same("channels") && same("block_size"));
}
// The port shows its own fields: ticked Custom shape, or a multi-port port (an output also when the input is multi-port)
const shapeCustom = (side, p) => true;   // the Custom shape box is hidden: the shape fields are always editable
function resetShape(side, p) {
  p.dims = false;                                         // no fixed layout
  p.formula_edit = p.size_formula_custom = p.pitch_formula_custom = false;   // derived Buffer size / Row pitch
  if (side === "inputs") {
    p.block_size = STREAM.samples; p.channels = STREAM.channels;
    p.block_size_fixed = false; p.channels_fixed = false;
  } else {
    p.same_as_input = true;
  }
}
function applyShapes() {
  for (const side of ["inputs", "outputs"]) {
    (state[side] || []).forEach((p, n) => {
      if (p.variadic || (side === "outputs" && varIn())) return;
      p.custom_shape = true;      // the box is hidden and treated as always ticked
      if (!p.custom_shape) resetShape(side, p);
    });
  }
}
// The Custom shape box and, unticked, the shape in words (read-only); ticked, the port's own Height / Width fields
function shapeFields(side, n, p, customHtml) {
  if (shapeCustom(side, p)) {
    if (p.variadic || (side === "outputs" && varIn())) return customHtml;
    return shapeBox(side, n, true) + customHtml;
  }
  // Unticked: the same boxes, filled with the defaults and read-only
  return shapeBox(side, n, false) + customHtml.replace(/<(input|select) /g, "<$1 disabled ");
}
const shapeBox = (side, n, on) => `
    <label class="chk wide" style="display:none" title="Tick only when the operator has a shape rule (FFT sizes, a [${STREAM.samples}, 1] input, a [1, ${STREAM.samples}] output); otherwise the shape follows the stream"><input type="checkbox" data-custom-shape="${side}.${n}"${on ? " checked" : ""}> Custom shape</label>`;

function axisField(side, n, k, label, ph) {
  const p = state[side][n];
  const isVariadicAxis = side === "inputs" && p.variadic && streamAxis() && AXIS_FIELD[streamAxis()] === k;
  return `
    <div class="f axis"><span>${label}${isVariadicAxis ? " per stream" : ""} <b>*</b></span>${txt(`${side}.${n}.${k}`, p[k], ph)}</div>`;
}
const shownAxis = (label, value, title = "") => `
    <div class="f axis"><span>${label}</span><input type="text" disabled value="${esc(value)}"${title ? ` title="${esc(title)}"` : ""}></div>`;
// The output axis an unticked Fixed box returns to: 'sum' for the axis a variadic input's streams
// differ in, else input0's axis name.
const outAxisDefault = k => (streamAxis() && AXIS_FIELD[streamAxis()] === k ? "sum" : inAxes()[k === "channels" ? 0 : 1]);

// A variadic output's axis, shown read-only: the split axis is set per stream by the signal chain
// (out_<axis>_list, adding up to input0's), the other axis is input0's.
const splitField = (label, axis, value, name, split) => (axis === split
  ? shownAxis(label, "per stream", `Each stream's ${axis}: the signal chain lists them in out_${axis}_list (they add up to ${name}), or splits evenly.`)
  : shownAxis(label, String(value).trim() || "—"));

// Where each input's C++ type comes from (dtype_source): "template" (its own template parameter: T for the first,
// T1, T2, ... for the others), "same:<j>" (the template parameter of input j, 0-based) or "fixed" (its one data type).
// Repaired whenever inputs are added, removed or re-sourced: at least one template input, "same" only of one.
const templateInputs = () => state.inputs.flatMap((p, i) => p.dtype_source === "template" ? [i] : []);
const templateName = i => i === (templateInputs()[0] ?? 0) ? "T" : `T${i}`;
function legacyDtypeSources(inputs, t) {
  // An older intake / draft: template_input is the template; an input with its data types shares it, else it is fixed
  const k = Number.isInteger(t) && t >= 0 && t < inputs.length ? t : 0;
  const key = p => [...(p.dtypes || [])].sort().join();
  inputs.forEach((p, i) => {
    if (typeof p.dtype_source === "string" && p.dtype_source) return;
    p.dtype_source = i === k ? "template" : key(p) === key(inputs[k]) ? `same:${k}` : "fixed";
  });
}
function normalizeDtypeSources() {
  const ins = state.inputs;
  if (!ins.length) return;   // source operator: no inputs to normalize
  const valid = s => s === "template" || s === "fixed" || /^same:\d+$/.test(s ?? "");
  ins.forEach((p, i) => { if (!valid(p.dtype_source)) p.dtype_source = i === 0 ? "template" : "same:0"; });
  if (ins.length < 2) ins[0].dtype_source = "template";
  // Input 1 may be fixed: when the template input is made fixed, the first input that shared its type becomes the
  // template (input 2 is T then); with none sharing it, every input is fixed and T is a one-type instantiation
  if (!ins.some(p => p.dtype_source === "template")) {
    const sharer = ins.findIndex(p => /^same:\d+$/.test(p.dtype_source));
    if (sharer >= 0) ins[sharer].dtype_source = "template";
  }
  const first = ins.findIndex(p => p.dtype_source === "template");
  ins.forEach((p, i) => {
    const m = /^same:(\d+)$/.exec(p.dtype_source);
    if (m && (+m[1] === i || ins[+m[1]]?.dtype_source !== "template")) p.dtype_source = first >= 0 ? `same:${first}` : "fixed";
  });
  // An input that shares input j's C++ type has input j's data types (check_problems requires the same set)
  ins.forEach(p => {
    const m = /^same:(\d+)$/.exec(p.dtype_source);
    if (m) p.dtypes = [...(ins[+m[1]].dtypes || [])];
  });
}
// Input n is removed: "same:j" of a later input moves down one; one that shared n is repaired by normalizeDtypeSources
function removeInputSources(n) {
  state.outputs.forEach(p => {      // an output typed by input k: later inputs move down; one typed by the removed input resets
    if (Number.isInteger(p.dtype_input)) { if (p.dtype_input > n) p.dtype_input -= 1; else if (p.dtype_input === n) delete p.dtype_input; }
  });
  state.inputs.forEach(p => {
    const m = /^same:(\d+)$/.exec(p.dtype_source ?? "");
    if (m) p.dtype_source = +m[1] > n ? `same:${+m[1] - 1}` : +m[1] === n ? "" : p.dtype_source;
  });
}
// The per-input "C++ type" dropdown: shown with several inputs
function dtypeSourceField(n) {
  if (state.inputs.length < 2) return "";
  const cur = state.inputs[n].dtype_source;
  const opts = [["template", `Template parameter (${templateName(n)})`],
    ...templateInputs().filter(j => j !== n).map(j => [`same:${j}`, `Same as Input ${j + 1} (${templateName(j)})`]),
    ["fixed", "Fixed type (one data type)"]];
  return `
      <label class="f" data-field="inputs.${n}.dtype_source" title="Template parameter: the input has its own C++ template type; Same as Input j: it shares input j's; Fixed type: it is one data type, not templated (Input 1 may be fixed too: the first template input is then T)"><span>C++ data type (template)</span>
        <select data-k="inputs.${n}.dtype_source" data-s="1">${opts.map(([v, t]) => `<option value="${v}"${v === cur ? " selected" : ""}>${t}</option>`).join("")}</select></label>`;
}

// Each port card shows its Data type(s) and C++ type; everything else sits in a "Details" section, closed unless the user
// opened it, the port has Custom shape / Custom formula on, or a Checks problem points inside it (renderIssues).
function formulaCustom(p) { return !!(p.formula_edit || p.size_formula_custom || p.pitch_formula_custom); }
const detailsOpen = p => p.ui_details ?? (!!p.custom_shape || formulaCustom(p));
const portDetails = (side, n, p, html) => `
    <details class="port-details" data-port="${side}.${n}"${detailsOpen(p) ? " open" : ""}><summary>Edit Shape</summary>
      <div class="grid">${html}
    </div></details>`;
// Buffer size / Row pitch: the derived values, read-only, until "Custom formula" is ticked
function formulaFields(side, n, p, size, dfltSize, pitch, dfltPitch) {
  const shapeOn = shapeCustom(side, p), on = shapeOn && formulaCustom(p), ro = on ? "" : " disabled";
  const box = (k, v, ph) => txt(`${side}.${n}.${k}`, v, ph).replace("<input ", `<input${ro} `);
  return `
      <label class="chk wide" title="${shapeOn ? "Tick to write the Buffer size / Row pitch formulas yourself; unticked they are derived from the shape and data type" : "Tick Custom shape first: without it the formulas follow the stream"}"><input type="checkbox" data-custom-formula="${side}.${n}"${on ? " checked" : ""}${shapeOn ? "" : " disabled"}> Custom formula</label>
      <label class="f wide"><span>Buffer size formula (bytes)</span>${box("size_formula", size, dfltSize)}</label>
      <label class="f wide"><span>Row pitch formula (bytes)</span>${box("pitch_formula", pitch, dfltPitch)}</label>`;
}

function renderInputs() {
  applyShapes();
  syncDefaultFormulas();
  normalizeDtypeSources();
  document.getElementById("inputs").innerHTML = state.inputs.map((p, n) => {
    const inOrder = !p.variadic && p.dims ? ["block_size", "channels"] : dimOrder();
    return `
    <div class="row"><div class="row-head"><span class="num">Input ${n + 1}</span>
      ${state.inputs.length === 1 && featureOrUsed("multi_port", p.variadic) ? `<label class="chk" title="Several connections on one input (fan-in), like concat">
        <input type="checkbox" data-bool="inputs.0.variadic"${p.variadic ? " checked" : ""}${varOut() || state.inplace ? " disabled" : ""}> Multi-port</label>
      ${p.variadic ? `<label class="chk" title="The axis that can differ between streams, or None when every stream has the same shape">Varies: <select data-k="inputs.0.stream_axis">
        ${dimOrder().map((k, i) => opt(STREAM_OF[k], p.stream_axis, DIM_LABEL[i])).join("")}
        ${opt("", p.stream_axis, "None")}</select></label>` : ""}` : ""}
      <span class="spacer"></span>
      ${!state.inplace ? `<button type="button" class="small" data-del="inputs.${n}">Remove</button>` : ""}</div>
    <div class="grid">
      ${(() => {      // sharing input j's C++ type: its data types are input j's, shown, not chosen
        const sh = /^same:(\d+)$/.exec(p.dtype_source ?? "");
        return sh ? `<label class="f wide" data-field="inputs.${n}.dtypes" title="This input has the C++ type of Input ${+sh[1] + 1}, so it takes that input's data types"><span>Data types (from Input ${+sh[1] + 1})</span>
        <input type="text" value="${esc((p.dtypes || []).join(", "))}" readonly></label>`
          : `<div class="f wide" data-field="inputs.${n}.dtypes"><span class="lbl">Data types <b>*</b></span>
        ${poolHtml(`inputs.${n}.dtypes`, DTYPES, p.dtypes)}</div>`;
      })()}${dtypeSourceField(n)}
    </div>${portDetails("inputs", n, p, `
      ${shapeFields("inputs", n, p, inOrder.map((k, i) => axisField("inputs", n, k, DIM_LABEL[i], k === "channels" ? STREAM.channels : STREAM.samples)).join(""))}
      ${p.variadic ? layoutSelect() : portLayoutSelect("inputs", p, n, null, shapeCustom("inputs", p))}
      ${!varIn() ? (() => {
        const dfltInPitch = helperInPitchFormula(p);
        const dfltInSize = helperInSizeFormula(p);
        // Each input has its own policy (memory.input entry n); a later one's follows its axes until edited
        const curSize = (n === 0 || p.size_formula_custom ? p.size_formula : "") || dfltInSize;
        const curPitch = (n === 0 || p.pitch_formula_custom ? p.pitch_formula : "") || dfltInPitch;
        return formulaFields("inputs", n, p, curSize, dfltInSize, shownPitch("inputs", n, p, curPitch), shownPitch("inputs", n, p, dfltInPitch));
      })() : ""}
      <label class="f wide"><span>Description</span>${txt(`inputs.${n}.description`, p.description, "Audio frames to process")}</label>`)}
  </div>`;
  }).join("");

  document.getElementById("add-input").classList.toggle("hidden", varIn());
}

// Outputs are re-rendered alone while input fields are typed in, so "Same as input" stays current.
function renderOutputs() {
  normalizeOutputSources();
  applyShapes();
  document.getElementById("add-output").classList.toggle("hidden", varOut() || state.outputs.length >= 8);
  const in0 = state.inputs[0] || newInput();
  const inDim = v => String(v).trim() || "—";   // input axis as entered: its name, or its fixed size
  document.getElementById("outputs").innerHTML = state.outputs.map((p, n) => {
    const refIn = refInput(p);
    const dfltOutPitch = helperOutPitchFormula(n, p);
    const dfltOutSize = helperOutSizeFormula(n, p, refIn);
    const curSize = p.size_formula || dfltOutSize;
    const curPitch = p.pitch_formula || dfltOutPitch;
    const isSame = !!p.same_as_input;
    const isDims = !p.variadic && (isSame ? !!refIn.dims : !!p.dims);
    const outOrder = isDims ? ["block_size", "channels"] : dimOrder();
    const curRefIdx = refInputIdx(p);
    const sameSelector = !state.inputs.length ? "" : `<span class="chk"${varIn() ? ' title="A multi-port input has several streams: give the output its own axes"' : ""}>
           <input type="checkbox" data-bool="outputs.${n}.same_as_input"${isSame && !varIn() ? " checked" : ""}${varIn() ? " disabled" : ""}><span>Same shape as</span>
           <select data-k="outputs.${n}.same_as_input_select" style="padding: 1px 4px; font-size: 12px; width: auto;"${!isSame || varIn() ? " disabled" : ""}>
             ${state.inputs.map((_, inIdx) => `<option value="${inIdx + 1}"${curRefIdx === inIdx ? " selected" : ""}>Input ${inIdx + 1}</option>`).join("")}
           </select></span>`;
    return `
    <div class="row"><div class="row-head"><span class="num">Output ${n + 1}</span>
      ${state.outputs.length === 1 && featureOrUsed("multi_port", p.variadic) ? `<label class="chk" title="Several connections on one output (fan-out), like split">
        <input type="checkbox" data-bool="outputs.${n}.variadic"${p.variadic ? " checked" : ""}${varIn() ? " disabled" : ""}> Multi-port</label>
      ${p.variadic ? `<label class="chk" title="The axis divided between the streams">Split: <select data-k="outputs.${n}.split_axis">
        ${dimOrder().map((k, i) => opt(STREAM_OF[k], p.split_axis, DIM_LABEL[i])).join("")}</select></label>` : ""}` : ""}
      <span class="spacer"></span><button type="button" class="small" data-del="outputs.${n}">Remove</button></div>
    <div class="grid">
      ${outputDtypeFields(p, n)}
    </div>${portDetails("outputs", n, p, `
      ${p.variadic ? "" : `<div class="f wide">${shapeCustom("outputs", p) ? sameSelector : sameSelector.replace(/<(input|select) /g, "<$1 disabled ")}</div>`}
      ${p.variadic ? dimOrder().map((k, i) => splitField(DIM_LABEL[i], STREAM_OF[k], in0[k], inAxes()[k === "channels" ? 0 : 1], p.split_axis)).join("")
        : shapeFields("outputs", n, p, isSame ? outOrder.map((k, i) => shownAxis(DIM_LABEL[i], inDim(refIn[k]))).join("")
          : outOrder.map((k, i) => axisField("outputs", n, k, DIM_LABEL[i], k === "channels"
          ? (streamAxis() === "channels" ? "sum" : `${inAxes()[0]} * 2`) : (streamAxis() === "samples" ? "sum" : inAxes()[1]))).join(""))}
      ${p.variadic ? layoutSelect() : portLayoutSelect("outputs", p, n, isDims, shapeCustom("outputs", p))}
      ${varOut() || state.inplace ? "" : formulaFields("outputs", n, p, curSize, dfltOutSize, shownPitch("outputs", n, p, curPitch), shownPitch("outputs", n, p, dfltOutPitch))}
      <label class="f wide"><span>Description</span>${txt(`outputs.${n}.description`, p.description, "Processed audio frames")}</label>`)}
  </div>`;
  }).join("");
}

// The generator numbers runtime arrays first, then scalar parameters; mirror that.
// The generator numbers runtime arrays first, then scalar parameters, after bypassMode (ID 0) when Bypass is ticked.
function runtimeId(n) {
  const rt = state.runtime;
  const arrays = rt.map((p, k) => [p, k]).filter(([p]) => isArray(p)).map(([, k]) => k);
  const scalars = rt.map((p, k) => [p, k]).filter(([p]) => !isArray(p)).map(([, k]) => k);
  return [...arrays, ...scalars].indexOf(n) + (state.bypass ? 1 : 0);
}
// Bypass copies the input to the output: one input, one output with the input's shape.
const bypassPossible = () => !state.inplace && state.inputs.length === 1 && !varIn() && state.outputs.length === 1 && !varOut()
  && !!state.outputs[0].same_as_input && state.outputs[0].dtype_relation !== "parameter";

// ---------- value conversion ----------
const isInt = v => /^[+-]?\d+$/.test(String(v).trim());
const isNum = v => /^[+-]?(\d+\.?\d*|\.\d+)([eE][+-]?\d+)?$/.test(String(v).trim());
// ---------- the Operator Spec the server reads (tisp_wrapper_registration_tool.py) ----------
// Numbers are written as numbers and names/formulas as strings. A value that is
// not valid for its field is written as typed, so the generator reports it too.
const guiJson = v => (v === undefined || v === null || v === "" ? "" : typeof v === "string" ? v : JSON.stringify(v));
const numOr = v => { const t = String(v ?? "").trim(); return isInt(t) ? parseInt(t, 10) : isNum(t) ? parseFloat(t) : t; };
function paramValue(p) {
  if (isStringType(p.type) && !isArray(p)) return String(p.value ?? "");     // text as typed
  const t = String(p.value ?? "").trim();
  if (t === "") return null;
  if (p.type === "bool") return t === "true";
  const one = x => (isFloatOrTpl(p) ? isNum(x) : isInt(x));
  const num = x => (isFloatOrTpl(p) ? parseFloat(x) : parseInt(x, 10));
  if (!isArray(p)) return one(t) ? num(t) : t;
  if (isArray(p) && /^\[\s*\[/.test(t)) {      // a 2-D default: rows kept as typed
    try {
      const rows = JSON.parse(t);
      const ok = r => Array.isArray(r) ? r.length > 0 && r.every(ok) : typeof r === "number";
      if (ok(rows)) return rows;
    } catch (e) { /* not JSON: reported by the generator */ }
    return t;
  }
  const items = t.replace(/^\[|\]$/g, "").split(",").map(x => x.trim()).filter(x => x !== "");
  if (!items.length || !items.every(one)) return t;
  return items.length === 1 && !t.startsWith("[") ? num(items[0]) : items.map(num);
}

// The node's library files, include paths and host build as the Operator Spec's library_generation (null when blank)
function libraryGenerationIntake(g) {
  const devs = state.info.devices.length ? state.info.devices : DEVICES;
  const clean = v => (Array.isArray(v) ? v : (v ? [v] : [])).map(x => String(x).trim()).filter(Boolean);
  const perDevice = map => Object.fromEntries(devs.map(d => [d, clean(map && map[d])]).filter(([, v]) => v.length));
  const libFiles = perDevice(g.lib_files), hostLibFiles = perDevice(g.host_lib_files), paths = clean(g.header_paths);
  if (!Object.keys(libFiles).length && !Object.keys(hostLibFiles).length && !paths.length && g.host_build !== "yes") return null;
  const hostLib = g.host_build === "yes"
    ? ((Object.values(hostLibFiles)[0] || [])[0] || (typeof g.host_lib === "string" ? g.host_lib.trim() : "")) : "";
  return {lib_files: libFiles, header_path: paths.join(" "), header_paths: paths, host_build: g.host_build === "yes",
    host_lib: hostLib, ...(Object.keys(hostLibFiles).length ? {host_lib_files: hostLibFiles} : {})};
}
function buildIntake() {
  const i = state.info;
  const param = p => {
    if (p.codegen) {       // only its value: a number, true / false or a formula
      const v = String(p.value ?? "").trim();
      const o = {name: p.name.trim(), type: p.type, value: v === "true" || v === "false" ? v === "true" : numOr(v), codegen: true};
      if (String(p.display_name ?? "").trim()) o.display_name = p.display_name.trim();
      if (p.tooltip.trim()) o.tooltip = p.tooltip.trim();
      return o;
    }
    dtmSyncType(p);
    const o = {name: p.name.trim(), type: p.type};
    if (String(p.display_name ?? "").trim()) o.display_name = p.display_name.trim();
    if (p.is_variadic_count) o.is_variadic_count = p.is_variadic_count;
    if (String(p.list_description ?? "").trim() && p.is_variadic_count === "outputs") o.list_description = p.list_description.trim();
    if (p.shape_only) o.shape_only = true;
    if (isArray(p)) { o.array = true; o.size = numOr(p.size); }
    if (!isFilePicker(p)) o.value = paramValue(p);
    else if (String(p.value ?? "").trim()) o.value = paramValue(p);      // a file picker's default is optional
    if (p.gui_widget) o.gui_widget = p.gui_widget === "textbox" ? "text_input" : p.gui_widget;
    if (p.tooltip.trim()) o.tooltip = p.tooltip.trim();
    if (hasChoices(p) && String(p.choices).trim()) {
      const pairs = parseChoices(p.choices);
      o.choices = pairs ? Object.fromEntries(pairs) : String(p.choices).trim();   // as typed: the generator reports it
    }
    if (hasRange(p)) {
      if (String(p.min ?? "").trim()) o.min = numOr(p.min);
      if (String(p.max ?? "").trim()) o.max = numOr(p.max);
    }
    if (STEP_WIDGETS.includes(p.gui_widget) && String(p.step ?? "").trim()) o.step = numOr(p.step);
    if (PRECISION_WIDGETS.includes(p.gui_widget) && isFloatOrTpl(p) && String(p.precision ?? "").trim()) o.precision = numOr(p.precision);
    if (p.gui_widget === "xy_pad") {
      if (String(p.xy_pad ?? "").trim()) o.xy_pad = p.xy_pad.trim();
      o.xy_axis = p.xy_axis || "x";
      const lab = (p.xy_labels || []).map(x => String(x ?? "").trim());
      if (lab.some(Boolean)) o.xy_labels = [lab[0] || "", lab[1] || ""];
      if (o.xy_axis === "x" && p.xy_corners) o.xy_corners = true;
    }
    if (p.gui_widget === "polar_pad" && String(p.polar_targets ?? "").trim()) {
      const pairs = parseChoices(p.polar_targets);
      o.polar_targets = pairs ? Object.fromEntries(pairs.map(([k, v]) => [k, numOr(v)])) : String(p.polar_targets).trim();   // as typed: the generator reports it
    }
    const colText = String(p.gui_columns ?? "").trim();
    if (p.gui_widget === "table" && colText) o.gui_columns = colText.split(",").map(x => x.trim());
    for (const k of ["gui_stage_configs", "gui_grouping", "gui_validate"]) {
      const t = String(p[k] ?? "").trim();
      if (!t) continue;
      try { o[k] = JSON.parse(t); } catch (e) { o[k] = t; }     // as typed: the generator reports it
    }
    if (isArray(p) && String(p.kernel_layout ?? "").trim()) o.kernel_layout = p.kernel_layout.trim();
    if (dtmActive(p)) {
      o.dtype_map_spec = {mode: "map", specifier: String(p.dtm.param ?? "").trim(),
        dtype_map: Object.fromEntries(p.dtm.rows.map(r => [String(r.k).trim(), r.v]).filter(([k]) => k !== ""))};
    } else if (p.dtype_map_spec && typeof p.dtype_map_spec === "object") o.dtype_map_spec = p.dtype_map_spec;   // not a map: kept as read, the generator reports it
    const cd = cdIntake(p);
    if (cd) o.conditional_disable = cd;
    if (p.gui_widget === "file_picker") {
      if (String(p.file_type ?? "").trim()) o.file_type = p.file_type.trim();
      if (String(p.placeholder ?? "").trim()) o.placeholder = p.placeholder.trim();
    }
    return o;
  };
  const c = state.code;
  const uses = CODE_LIBS.includes(i.library) ? [i.library] : [...(c.uses || [])];   // an SDK node's own library, else the ones its code names
  const applyCode = state.runtime.length ? c.apply_params_code : "";
  return {
    name: i.name.trim(),
    ...(String(i.display_name ?? "").trim() ? {display_name: i.display_name.trim()} : {}),
    description: i.description.trim(),
    doc_path: i.doc_path.trim(),
    uses_fft: feature("uses_fft") && (i.library === "fftlib" || !!i.uses_fft),   // always false for a custom library
    uses_handle: hasHandle(),
    id: numOr(i.id),
    library: i.library,
    supported_layouts: [...i.layouts],
    default_layout: i.layouts.length > 1 ? i.default_layout : null,
    supported_devices: [...i.devices],
    gui: {group: state.gui.group.trim(), icon_widget: state.gui.icon_widget.trim(),
          shape_widget: state.gui.shape_widget || ""},
    inputs: state.inputs.map((p, n) => {
      const inp = {name: p.name || portName("input", n), channels: String(p.channels ?? "").trim(),
        block_size: String(p.block_size ?? "").trim(), dtypes: [...p.dtypes],
        ...(state.inputs.length > 1 ? {dtype_source: p.dtype_source} : {}),
        ...(p.dims && !p.variadic ? {dims: true} : {}),
        ...(varIn() ? {variadic: true, stream_axis: streamAxis(), count_param: p.count_param || "num_inputs"} : {})};
      if (String(p.description ?? "").trim()) inp.description = p.description.trim();
      // input0's formulas are its memory.input policy; a later input's are its default, as the form shows them
      // every input's formulas: as edited, else its default over its own axes (a later one's follows its axes)
      const size = n === 0 || p.size_formula_custom ? String(p.size_formula ?? "").trim() : helperInSizeFormula(p);
      const pitch = n === 0 || p.pitch_formula_custom ? String(p.pitch_formula ?? "").trim() : helperInPitchFormula(p);
      if (size) inp.size_formula = numOr(size);
      if (pitch) inp.pitch_formula = numOr(pitch);
      if (String(p.pitch_key ?? "").trim()) inp.pitch_key = p.pitch_key.trim();   // imported name, kept
      return inp;
    }),
    // A same-as-input output repeats input0's values, so the file shows what the output is.
    outputs: state.outputs.map((p, n) => {
      // A parameter-typed output takes the shared parameter (the node's one TOut), held by the first such output
      const o = explicitOutputs() ? p : dtypeOwner();
      let dtype = {};
      if (p.dtype_relation === "parameter" && o) {
        dtype = {dtype_relation: "parameter",
          dtype_parameter: String(o.dtype_parameter ?? "").trim(), dtype_choices: dtypeChoicesIntake(o.dtype_choices),
          ...((parseDtypeChoices(o.dtype_choices) || []).some(([d]) => d === o.dtype_default) ? {dtype_default: o.dtype_default} : {}),
          ...(String(o.dtype_description ?? "").trim() ? {dtype_description: o.dtype_description.trim()} : {}),
          ...(String(o.dtype_display_name ?? "").trim() ? {dtype_display_name: o.dtype_display_name.trim()} : {}),
          ...(o.unspecified_dtype ? {unspecified_dtype: o.unspecified_dtype} : {}),
          ...(o.dtype_allowed && typeof o.dtype_allowed === "object" ? {dtype_allowed: o.dtype_allowed} : {})};
      } else if (p.dtype_relation === "map") {
        dtype = {dtype_relation: "map",
          dtype_map: typeof p.dtype_map === "object" && p.dtype_map !== null
            ? p.dtype_map
            : Object.fromEntries(parseChoices(p.dtype_map) || [])};
      } else if (p.dtype_relation === "fixed") {
        dtype = {dtype_relation: "fixed",
          dtype_fixed: String(p.dtype_fixed ?? "").trim() || "float32"};
      }
      if (varOut()) {
        return {name: p.name || portName("output", n), ...(String(p.description ?? "").trim() ? {description: p.description.trim()} : {}),
          variadic: true, split_axis: p.split_axis, count_param: p.count_param || "num_outputs", ...dtype};
      }
      const refIn = refInput(p);
      const src = p.same_as_input ? refIn : p;
      const sameVal = !p.same_as_input ? false : (refInputIdx(p) === 0 ? true : refInputIdx(p) + 1);
      const out = {name: p.name || portName("output", n), same_as_input: sameVal, channels: String(src.channels ?? "").trim(),
        block_size: String(src.block_size ?? "").trim(), ...dtype,
        ...(explicitOutputs() && p.dtype_source ? {dtype_source: p.dtype_source} : {}),
        ...(Number.isInteger(p.dtype_input) ? {dtype_input: p.dtype_input} : {})};
      if (p.dims && !p.same_as_input) out.dims = true;      // layout-free [height, width], as peak_absolute_value
      if (String(p.description ?? "").trim()) out.description = p.description.trim();
      // every output's formulas: as edited, else its default over its own axes (a later one's follows its axes)
      const size = n === 0 || p.size_formula_custom ? String(p.size_formula ?? "").trim() : helperOutSizeFormula(n, p, refIn);
      const pitch = n === 0 || p.pitch_formula_custom ? String(p.pitch_formula ?? "").trim() : helperOutPitchFormula(n, p);
      if (size && !state.inplace) out.size_formula = numOr(size);      // an in-place node has no output buffer policy
      if (pitch && !state.inplace) out.pitch_formula = numOr(pitch);
      if (String(p.pitch_key ?? "").trim() && !state.inplace) out.pitch_key = p.pitch_key.trim();   // imported name, kept
      return out;
    }),
    states: state.states.map(st => {
      const o = {name: st.name.trim()};
      if (st.custom) {
        o.size = String(st.size).trim() ? numOr(st.size) : null;
        const align = String(st.alignment ?? "").trim();
        if (align && align !== SOC_ALIGNMENT) o.alignment = numOr(align);
      } else {
        o.size = numOr(formatStatePlainSize(st.rows, st.cols));
        if (st.circular) o.circular = st.always_circular ? true : String(st.circular_when ?? "").trim() || CIRCULAR_WHEN;
        if (st.circular && st.keep && st.keep.basis === stateBasis(st)) Object.assign(o, st.keep.own);
      }
      if (String(st.description ?? "").trim()) o.description = st.description.trim();
      if (st.clear_on_reset === false) o.clear_on_reset = false;
      if (st.residence) o.residence = st.residence;    // kept from an import: the form has no field for it
      return o;
    }),
    scratch: state.scratch.needed === "yes" ? numOr(state.scratch.size) : null,
    ...(state.scratch.needed === "yes" && String(state.scratch.description ?? "").trim()
      ? {scratch_description: state.scratch.description.trim()} : {}),
    build_time_params: state.build.map(param),
    bypass: !!state.bypass,
    ...(state.inplace ? {inplace: true} : {}),
    ...(state.bypass && String(state.bypass_description ?? "").trim() ? {bypass_description: state.bypass_description.trim()} : {}),
    ...layoutIntake(),
    ...(state.template_output_only ? {template_output_only: true} : {}),
    runtime_params: state.runtime.map(param),
    // Apply runtime parameters only with runtime parameters to apply (its box is hidden without them).
    // global_definition: an older draft's, which the server joins to the includes (upgradedIncludes)
    code: c.includes || c.global_definition || c.construction_code || c.execute_code || applyCode || uses.length
      ? {...(c.includes ? {includes: c.includes} : {}), ...(c.global_definition ? {global_definition: c.global_definition} : {}),
         construction_code: c.construction_code, execute_code: c.execute_code,
         ...(applyCode ? {apply_params_code: applyCode} : {}), uses} : null,
    library_generation: feature("third_party_libs") ? libraryGenerationIntake(state.libgen) : null,
    shape_helpers: axesIntake(state.shape_helpers),
    pyeval: feature("pyeval") ? pyevalIntake(state.pyeval) : null,
    sdk_cases: feature("sdk_cases") ? sdkCasesIntake(state.sdk_cases, defaultCaseTable()) : null,
    ...(feature("testing_section") ? {tolerance: toleranceIntake(state.tolerance), signal_chain: signalChainIntake(state.signal_chain)} : {}),
  };
}
const intakeText = () => JSON.stringify(buildIntake(), null, 2) + "\n";

// An Operator Spec back into the form's fields (Import; the server reads a master JSON into one first). formStates:
// each state's form fields, as the server's form_import gives them.
const stateBasis = st => JSON.stringify([st.rows, st.cols, !!st.circular, !!st.always_circular, st.circular_when]);
function fromIntake(d, preserveCode = false, formStates = []) {
  const s = blank(), str = v => (v === null || v === undefined ? "" : String(v));
  Object.assign(s.info, {name: str(d.name), display_name: str(d.display_name), id: str(d.id), library: (d.library && LIBRARIES.includes(d.library)) ? d.library : s.info.library,
    description: str(d.description), doc_path: str(d.doc_path), uses_fft: !!d.uses_fft, layouts: d.supported_layouts || s.info.layouts,
    devices: d.supported_devices || s.info.devices});
  s.info.default_layout = d.default_layout || s.info.layouts[0] || "interleaved";
  if (d.gui) s.gui = {group: str(d.gui.group) || "Utilities", icon_widget: str(d.gui.icon_widget),
                      shape_widget: str(d.gui.shape_widget)};
  if (Array.isArray(d.inputs)) {
    const oldMaxChannels = d.inputs.find(p => p.max_channels !== undefined && p.max_channels !== null && String(p.max_channels).trim() !== "")?.max_channels;
    if (oldMaxChannels !== undefined && !s.signal_chain.max_channels) {
      s.signal_chain.max_channels = str(oldMaxChannels);
    }
    s.inputs = d.inputs.map(p => {
      const inp = newInput();
      for (const k of ["channels", "block_size"]) if (p[k] !== undefined) { inp[k] = str(p[k]); inp[k + "_fixed"] = isFixed(inp[k]); }
      inp.custom_shape = undefined;      // OFF or ON is detected when the port is drawn (applyShapes)
      if (typeof p.name === "string" && p.name) inp.name = p.name;      // the master JSON's port name, kept
      if (p.dtypes) inp.dtypes = p.dtypes.filter(x => DTYPES.includes(x));
      if (typeof p.dtype_source === "string") inp.dtype_source = p.dtype_source;
      inp.variadic = !!p.variadic;
      if (p.dims && !p.variadic) inp.dims = true;      // layout-free [height, width] (mat_trans)
    inp.stream_axis = p.stream_axis || "";
    if (p.count_param) inp.count_param = p.count_param;
    else if (inp.variadic) inp.count_param = "num_inputs";
    const isStdInSize = sameText(p.size_formula, helperInSizeFormula(inp));
    const isStdInPitch = sameText(p.pitch_formula, helperInPitchFormula(inp));
    if (p.size_formula !== undefined && p.size_formula !== null && String(p.size_formula).trim() && !isStdInSize) {
      inp.size_formula = str(p.size_formula);
      inp.size_formula_custom = true;
    } else {
      inp.size_formula = "";
      inp.size_formula_custom = false;
    }
    if (p.pitch_formula !== undefined && p.pitch_formula !== null && String(p.pitch_formula).trim() && !isStdInPitch) {
      inp.pitch_formula = str(p.pitch_formula);
      inp.pitch_formula_custom = true;
    } else {
      inp.pitch_formula = "";
      inp.pitch_formula_custom = false;
    }
    if (!inp.size_formula_custom) inp.size_formula = helperInSizeFormula(inp);
    if (!inp.pitch_formula_custom) inp.pitch_formula = helperInPitchFormula(inp);
    if (typeof p.pitch_key === "string" && p.pitch_key.trim()) inp.pitch_key = p.pitch_key;
    inp.description = str(p.description);
    return inp;
  });
  }
  if (Array.isArray(d.outputs)) s.outputs = d.outputs.slice(0, 8).map((p, n) => {
    let out;
    if (p.variadic) {
      out = Object.assign(newOutput(), {variadic: true, split_axis: p.split_axis || "channels", count_param: p.count_param || "num_outputs"});
    } else if (p.same_as_input === false) {
      out = Object.assign(newOutput(), {same_as_input: false, channels: str(p.channels), channels_fixed: isFixed(p.channels),
        block_size: str(p.block_size), block_size_fixed: isFixed(p.block_size)});
    } else {
      const sameVal = (p.same_as_input === undefined || p.same_as_input === true) ? true : numOr(p.same_as_input);
      out = Object.assign(newOutput(), {same_as_input: sameVal});
    }
    out.custom_shape = undefined;      // OFF or ON is detected when the port is drawn (applyShapes)
    if (typeof p.name === "string" && p.name) out.name = p.name;
    if (p.same_as_input === false && p.dims) out.dims = true;
    if (p.dtype_relation === "parameter") {
      const text = dtypeChoicesText(p.dtype_choices), choices = (parseDtypeChoices(text) || []).map(([d]) => d);
      Object.assign(out, {dtype_relation: "parameter", dtype_parameter: str(p.dtype_parameter), dtype_choices: text,
        dtype_default: choices.includes(p.dtype_default) ? p.dtype_default : choices[0] || "",
        dtype_description: str(p.dtype_description), dtype_display_name: str(p.dtype_display_name),
        ...(p.unspecified_dtype ? {unspecified_dtype: p.unspecified_dtype} : {}),
        ...(p.dtype_allowed && typeof p.dtype_allowed === "object" ? {dtype_allowed: p.dtype_allowed} : {})});     // per input type, kept as read
    } else if (p.dtype_relation === "map") {
      Object.assign(out, {
        dtype_relation: "map",
        dtype_map: p.dtype_map && typeof p.dtype_map === "object" ? p.dtype_map : {}
      });
    } else if (p.dtype_relation === "fixed") {
      Object.assign(out, {
        dtype_relation: "fixed",
        dtype_fixed: str(p.dtype_fixed) || "float32"
      });
    }
    if (typeof p.dtype_source === "string" && p.dtype_source) out.dtype_source = p.dtype_source;
    if (Number.isInteger(p.dtype_input)) out.dtype_input = p.dtype_input;
    const refIn = refInput(out, s.inputs);
    const isStdOutSize = sameText(p.size_formula, helperOutSizeFormula(n, out, refIn));
    const isStdOutPitch = sameText(p.pitch_formula, helperOutPitchFormula(n, out, refIn));
    if (p.size_formula !== undefined && p.size_formula !== null && String(p.size_formula).trim() && !isStdOutSize) {
      out.size_formula = str(p.size_formula);
      out.size_formula_custom = true;
    } else {
      out.size_formula = "";
      out.size_formula_custom = false;
    }
    if (p.pitch_formula !== undefined && p.pitch_formula !== null && String(p.pitch_formula).trim() && !isStdOutPitch) {
      out.pitch_formula = str(p.pitch_formula);
      out.pitch_formula_custom = true;
    } else {
      out.pitch_formula = "";
      out.pitch_formula_custom = false;
    }
    if (!out.size_formula_custom) out.size_formula = helperOutSizeFormula(n, out, refIn);
    if (!out.pitch_formula_custom) out.pitch_formula = helperOutPitchFormula(n, out, refIn);
    if (typeof p.pitch_key === "string" && p.pitch_key.trim()) out.pitch_key = p.pitch_key;
    out.description = str(p.description);
    return out;
  });
  // any output that states its C++ type makes every output state one ("" is input 1's type)
  if (s.outputs.some(o => o.dtype_source)) s.outputs.forEach(o => { o.dtype_source = o.dtype_source || ""; });
  else s.outputs.forEach(o => { delete o.dtype_source; });
  // A state the form can rebuild from its dimensions and circular choice (the same size and alignment) is
  // shown that way; any other (align_up rows, a condition of its own) is a custom state with its formulas as given.
  s.states = (d.states || []).map((st, k) => {
    const f = {...newState(), ...(formStates[k] || {name: String(st.name ?? "")})};
    // a circular state's own formulas (circular_size / circular_alignment / plain alignment): kept while its Height, Width
    // and circular choice are as imported, so the master JSON gives them back as written
    const own = Object.fromEntries(["circular_size", "circular_alignment", "alignment"].filter(k => st[k] !== undefined && st[k] !== null && st[k] !== "").map(k => [k, st[k]]));
    if (st.circular && !f.custom && Object.keys(own).length) f.keep = {own, basis: stateBasis(f)};
    return f;
  });
  s.scratch = d.scratch === null || d.scratch === undefined ? {needed: "no", size: "", description: ""}
    : {needed: "yes", size: str(d.scratch), description: str(d.scratch_description)};
  s.handle = {needed: d.uses_handle === false ? "no" : "yes"};
  const param = p => {
    const o = {name: str(p.name), display_name: str(p.display_name), type: isStringType(p.type) ? "string" : p.type || "int32_t", array: !!p.array, size: str(p.size),
      value: p.codegen ? str(p.value) : p.type === "bool" ? String(!!p.value) : Array.isArray(p.value) ? (p.value.some(Array.isArray) ? JSON.stringify(p.value) : p.value.join(", ")) : str(p.value),
      gui_widget: p.gui_widget || "", tooltip: str(p.tooltip || p.description),   // an older file: its description
      choices: p.choices && typeof p.choices === "object" ? Object.entries(p.choices).map(([k, v]) => `${k}=${v}`).join(", ") : str(p.choices),
      min: str(p.min), max: str(p.max), step: str(p.step),
      file_type: str(p.file_type || "csv"), placeholder: str(p.placeholder), precision: str(p.precision),
      xy_pad: str(p.xy_pad), xy_axis: str(p.xy_axis || "x"), xy_labels: Array.isArray(p.xy_labels) ? [str(p.xy_labels[0]), str(p.xy_labels[1])] : ["", ""],
      xy_corners: !!p.xy_corners,
      polar_targets: p.polar_targets && typeof p.polar_targets === "object" ? Object.entries(p.polar_targets).map(([k, v]) => `${k}=${v}`).join(", ") : str(p.polar_targets),
      codegen: !!p.codegen};
    if (p.is_variadic_count) o.is_variadic_count = p.is_variadic_count;
    const ms = p.dtype_map_spec;
    if (ms && typeof ms === "object" && ms.mode === "map" && ms.specifier !== "input_dtype" && ms.specifier !== "output_dtype") {
      const param = str(ms.specifier);
      o.dtm = {src: "param", param, sig: `loaded:param:${param}`,
        rows: Object.entries(ms.dtype_map && typeof ms.dtype_map === "object" ? ms.dtype_map : {}).map(([k, v]) => ({k: str(k), v: str(v)}))};
    } else if (ms && typeof ms === "object") o.dtype_map_spec = ms;   // not a map: kept as read, the generator reports it
    Object.assign(o, {shape_only: !!p.shape_only,
      list_description: str(p.list_description),
      gui_columns: Array.isArray(p.gui_columns) ? p.gui_columns.join(", ") : str(p.gui_columns),
      gui_stage_configs: guiJson(p.gui_stage_configs), gui_grouping: guiJson(p.gui_grouping), gui_validate: guiJson(p.gui_validate),
      kernel_layout: str(p.kernel_layout), cond: cdFromSpec(p.conditional_disable)});
    return o;
  };
  s.build = (d.build_time_params || []).map(param);
  s.runtime = (d.runtime_params || []).map(param);
  s.bypass = !!d.bypass;
  s.bypass_description = str(d.bypass_description);
  s.inplace = !!d.inplace;
  const lp = d.layout_param;
  s.layout = lp && typeof lp === "object"
    ? {default: str(lp.default ?? "1"), tooltip: str(lp.tooltip || lp.description), suppress: false,
       enum: lp.enum && typeof lp.enum === "object" ? Object.entries(lp.enum).map(([k, v]) => `${k}=${v}`).join(", ") : str(lp.enum)}
    : {default: "1", tooltip: "", enum: "", suppress: lp === false};
  s.template_output_only = !!d.template_output_only;
  s.template_input = Number.isInteger(d.template_input) && d.template_input >= 0 ? d.template_input : 0;
  legacyDtypeSources(s.inputs, s.template_input);    // an older intake's template_input

  if (s.inputs[0]?.variadic) {
    const cName = s.inputs[0].count_param || "num_inputs";
    s.inputs[0].count_param = cName;
    const existing = s.build.find(p => p.is_variadic_count === "inputs" || p.name === cName);
    if (existing) {
      existing.is_variadic_count = "inputs";
    } else {
      s.build.push({name: cName, display_name: COUNT_NAMES.inputs, type: "int32_t", array: false, size: "", value: "2",
        min: "2", max: "8", step: "", gui_widget: "textbox",
        tooltip: "Number of input streams (2 to 8). TVM sets this automatically from connected inputs.",
        choices: "", is_variadic_count: "inputs"});
    }
  }
  if (s.outputs[0]?.variadic) {
    const cName = s.outputs[0].count_param || "num_outputs";
    s.outputs[0].count_param = cName;
    const existing = s.build.find(p => p.is_variadic_count === "outputs" || p.name === cName);
    if (existing) {
      existing.is_variadic_count = "outputs";
    } else {
      s.build.push({name: cName, display_name: COUNT_NAMES.outputs, type: "int32_t", array: false, size: "", value: "2",
        min: "2", max: "8", step: "", gui_widget: "textbox",
        tooltip: "Number of output streams (2 to 8). TVM sets this automatically from connected output streams.",
        choices: "", is_variadic_count: "outputs"});
    }
  }
  // The mode parameter a circular state is conditional on is the form's: it goes when no state needs it
  for (const p of s.build) {
    if (p.name === CIRCULAR_MODE && s.states.some(st => !st.custom && st.circular && !st.always_circular)
      && String(p.choices ?? "").replace(/\s+/g, "") === "0=Linear,1=Circular") p.circular_mode = true;
  }
  if (preserveCode) {
    if (typeof state !== "undefined" && state) {
      if (state.code) s.code = JSON.parse(JSON.stringify(state.code));
      if (state.libgen) s.libgen = JSON.parse(JSON.stringify(state.libgen));
    }
  } else {
    if (d.code) Object.assign(s.code, d.code, {uses: (d.code.uses || []).filter(u => !CODE_LIBS.length || CODE_LIBS.includes(u))});
    if (d.library_generation) {
      const g = d.library_generation;
      const wrapLibMap = m => Object.fromEntries(Object.entries(m || {}).map(([dev, v]) => [dev, Array.isArray(v) ? v : (v ? [v] : [])]));
      const wrapHeaderPaths = v => Array.isArray(v) ? v : (typeof v === "string" && v ? [v] : []);
      s.libgen = {lib_files: wrapLibMap(g.lib_files), header_paths: wrapHeaderPaths(g.header_paths ?? g.header_path),
        host_build: g.host_build ? "yes" : "no", host_lib: typeof g.host_lib === "string" ? str(g.host_lib) : "",
        host_lib_files: wrapLibMap(g.host_lib_files || (typeof g.host_lib === "object" && g.host_lib ? g.host_lib : {}))};
    }
  }
  if (d.shape_helpers && typeof d.shape_helpers === "object") s.shape_helpers = {computed: axesRows(d.shape_helpers.computed), allowed: axesRows(d.shape_helpers.allowed, true)};
  const lines = v => (Array.isArray(v) ? v.map(str) : v === null || v === undefined ? [] : [str(v)]);
  if (d.pyeval && typeof d.pyeval === "object") {
    const pe = d.pyeval;
    const args = pe.args && typeof pe.args === "object" ? pe.args : {};
    s.pyeval = {model: str(pe.model), args: Object.entries(args).map(([k, v]) => `${k}: ${str(v)}`).join("\n")};
  }
  if (d.sdk_cases && typeof d.sdk_cases === "object") {
    const sc = d.sdk_cases, cfg = sc.config && typeof sc.config === "object" ? sc.config : {};
    s.sdk_cases = {csv: str(sc.csv), where: str(sc.where), import: lines(sc.import).join(", "),
      config: Object.entries(cfg).map(([k, v]) => `${k}: ${typeof v === "string" && !isNum(v) ? v : JSON.stringify(v)}`).join("\n")};
  }
  if (d.tolerance && typeof d.tolerance === "object") s.tolerance = toleranceForm(d.tolerance);
  if (d.signal_chain && typeof d.signal_chain === "object") {
    const portLimit = s.signal_chain.max_channels;   // an older port-level max_channels, moved above
    s.signal_chain = signalChainForm(d.signal_chain);
    if (!s.signal_chain.max_channels && portLimit) s.signal_chain.max_channels = portLimit;
  }
  return s;
}

// ---------- checks: the server's (check_problems), each about an Operator Spec field ----------
// The form field an Operator Spec path is shown in ("runtime_params.2.value" -> "runtime.2.value"); a row, the first
// field of the row
const FIELD_OF = {name: "info.name", id: "info.id", library: "info.library", description: "info.description",
  doc_path: "info.doc_path", supported_layouts: "info.layouts", default_layout: "info.layouts",
  supported_devices: "info.devices", "gui.group": "gui.group", "gui.shape_widget": "gui.group", "gui.icon_widget": "gui.group", scratch: "scratch.size", uses_handle: "handle.needed",
  scratch_description: "scratch.description", bypass: "bypass", bypass_description: "bypass", inplace: "inplace", layout_param: "layout.default", "layout_param.enum": "layout.enum", "layout_param.default": "layout.default", template_output_only: "template_output_only", template_input: "inputs.0.dtype_source", "code.uses": "code.includes",
  inputs: "inputs.0.channels", outputs: "outputs.0.channels", library_generation: "libgen.header_paths", "code.uses": "code.includes",
  shape_helpers: "shape_helpers.computed", "shape_helpers.computed": "shape_helpers.computed", "shape_helpers.allowed": "shape_helpers.allowed", pyeval: "pyeval.model", sdk_cases: "sdk_cases.csv", tolerance: "tolerance.lsb",
  signal_chain: "signal_chain.ranges"};
function formField(path) {
  if (!path) return null;
  if (FIELD_OF[path]) return FIELD_OF[path];
  const p = path.replace(/^build_time_params\./, "build.").replace(/^runtime_params\./, "runtime.")
    .replace(/^library_generation\.lib_files\./, "libgen.lib_files.");
  const row = p.match(/^(inputs|outputs|states|build|runtime)\.(\d+)$/);
  if (row) return `${p}.${{inputs: "channels", outputs: "description", states: "name", build: "name", runtime: "name"}[row[1]]}`;
  return p;
}

function fieldEl(at) {
  return document.querySelector(`[data-field="${at}"]`) ||
    document.querySelector(`[data-k="${at}"]`)?.closest(".f");
}

let lastIssues = [];    // the server's problems, at their form fields
function renderIssues(problems) {
  const own = cdProblems();
  problems = [...own, ...(problems || []).filter(p => !own.some(o => o.field === p.field))];
  const issues = (problems || []).map(p => ({msg: p.msg, at: formField(p.field)}));
  document.querySelectorAll(".invalid").forEach(el => el.classList.remove("invalid"));
  for (const it of issues) {
    const el = it.at && fieldEl(it.at);
    if (!el) continue;
    const fold = el.closest("details"); if (fold) fold.open = true;
    const pd = el.closest("details.port-details");      // a problem inside a port's Details keeps it open across re-renders
    if (pd) { const [side, k] = pd.dataset.port.split("."); if (state[side]?.[+k]) state[side][+k].ui_details = true; pd.open = true; }
    el.classList.add("invalid");
    el.querySelector(".checks, .dtype-list, details.multi")?.classList.add("invalid");
  }
  document.getElementById("issues").innerHTML = issues.length
    ? issues.map((it, n) => `<button class="msg err go" data-go="${n}">${esc(it.msg)}</button>`).join("")
    : `<div class="msg ok">No problems found in the fields.</div>`;
  lastIssues = issues;
  if (!document.getElementById("sc-values").contains(document.activeElement)) renderValueRules();
  document.getElementById("issues").onclick = e => {
    const b = e.target.closest("[data-go]"); if (!b) return;
    const el = fieldEl(issues[+b.dataset.go].at); if (!el) return;
    el.scrollIntoView({behavior: "smooth", block: "center"});
    const target = el.querySelector("input,select,textarea") || el;
    target.focus({preventScroll: true});
    target.classList.remove("flash"); void target.offsetWidth; target.classList.add("flash");
  };
}
// Stateful follows the state buffers (Yes when there are any) until the user sets it
function syncStateful() {
  const sc = state.signal_chain;
  if (sc.stateful_manual) return;
  sc.stateful = state.states.length ? "true" : "false";
  const el = document.querySelector('[data-k="signal_chain.stateful"]');
  if (el) el.value = sc.stateful;
}
document.addEventListener("change", e => {        // capture: set before the field's own handler refreshes
  if (e.target?.dataset?.k === "signal_chain.stateful") state.signal_chain.stateful_manual = true;
}, true);
function refresh() {
  syncStateful();
  testPlaceholders();
  syncConversions();
  persist();
  showOutput();
  schedulePreview();
}


// ---------- Signal chain tests: the ranges picker ----------
// One row per parameter: a dropdown of "(automatic)" (blank: no rule written) and the generator functions the
// tool read from the Python source (server.valueGenerators: value_generators.py; operator_specific among them,
// for which a second dropdown lists server.valueFunctions: operator_value_generators.py), then an input for
// exactly that function's arguments: the needed ones, the optional ones folded away, max for a sampled
// generator, and dims when the parameter's shape needs it (derived.valueDims). The entry is stored in
// test.signal_chain.ranges.<parameter> as {"generator": "<name>", <its arguments>} (operator_specific: plus
// "function"). A new kind of rule is a new decorated function in those two files; it appears here by itself.
const OPERATOR_SPECIFIC = "operator_specific";
const generatorList = () => server?.valueGenerators || [];
const functionList = () => server?.valueFunctions || [];
const generatorInfo = name => generatorList().find(g => g.name === name);
const functionInfo = name => functionList().find(f => f.name === name);
// A typed value as JSON, or as the text itself when it is not: the server's check reports it
function parseJson(text) {
  try { return JSON.parse(text); } catch (err) { return text; }
}
const jsonText = v => (typeof v === "string" ? v : JSON.stringify(v));
// Parameters that can take a range: not the codegen constants (enableMMA, ...), which are not test parameters
const ruleParamNames = () => [...state.build, ...state.runtime].filter(p => !p.codegen).map(p => (p.name || "").trim()).filter(Boolean);
// The server's problems about the ranges (the checks name a parameter as 'name')
const valueProblems = () => (lastIssues || []).filter(i => i.at === "signal_chain.ranges");
// The keys a rule reads: its generator's (without `function`) and its function's
function ruleKeys(rule) {
  const gen = generatorInfo(rule.generator), fn = rule.generator === OPERATOR_SPECIFIC ? functionInfo(rule.function) : null;
  if (!gen) return null;
  return {sampled: gen.sampled, needs: [...gen.needs.filter(k => k !== "function"), ...(fn?.needs || [])],
    optional: [...gen.optional, ...(fn?.optional || [])], fn};
}

// The parameters that need a rule (derived.valueStarters) get a starter entry, once each: one the user set
// back to SDK cases stays so. True when an entry was added.
const removedStarters = new Set();
function addStarterRules() {
  const ranges = state.signal_chain.ranges ||= {};
  let added = false;
  for (const [param, rule] of Object.entries(derived.valueStarters || {})) {
    if (param in ranges || removedStarters.has(param)) continue;
    ranges[param] = JSON.parse(JSON.stringify(rule));
    added = true;
  }
  if (added) persist();
  return added;
}
function keyInput(param, field, name, value, label, required) {
  return `<label class="f"><span>${esc(label)}${required ? " <b>*</b>" : ""}</span><input type="text" spellcheck="false"
    data-sv="${field}" data-sv-param="${esc(param)}" data-sv-name="${esc(name)}" value="${esc(value === undefined ? "" : jsonText(value))}"></label>`;
}
function ruleRow(param, rule) {
  const name = String(rule?.generator ?? "");
  const keys = rule ? ruleKeys(rule) : null;
  const isFn = name === OPERATOR_SPECIFIC;
  // blank = (automatic): no rule is written; a rule naming a generator the list hides (sdk_cases, carrying dims) is kept as its own option
  const hidden = name && !generatorInfo(name) ? opt(name, name, `${name} (dims only)`) : "";
  const options = `<option value=""${rule ? "" : " selected"}>(automatic)</option>` + hidden + generatorList().map(g => opt(g.name, name)).join("");
  const fname = String(rule?.function ?? "");
  const fnOptions = `<option value="">— choose —</option>` + functionList().map(f => opt(f.name, fname)).join("");
  const unknownFn = isFn && functionList().length > 0 && fname !== "" && !functionInfo(fname);
  const dimsNeeded = derived.valueDims?.[param] || [];
  let body = "";
  if (keys && (!isFn || keys.fn)) {
    const need = keys.needs.map(k => keyInput(param, "key", k, rule[k], k, true)).join("");
    const optional = keys.optional.map(k => keyInput(param, "key", k, rule[k], k, false)).join("");
    const mods = keys.sampled && !keys.needs.includes("max")
      ? keyInput(param, "max", "max", rule.max, "max (upper bound)", false) : "";
    const axes = [...new Set([...dimsNeeded, ...Object.keys(rule.dims || {})])];
    const dims = axes.map(a => keyInput(param, "dims", a, rule.dims?.[a]?.choices, `dims.${a} choices`, dimsNeeded.includes(a))).join("");
    const why = dimsNeeded.length
      ? `<p class="hint">dims: ${esc(dimsNeeded.join(", "))} is defined from ${esc(param)}'s own size, so give the values to try (e.g. [${STREAM.channels}]; add 1 for a shared row).</p>` : "";
    body = `<div class="grid keys">${need}${mods}${dims}</div>${why}`
      + (optional ? `<details${keys.optional.some(k => rule[k] !== undefined) ? " open" : ""}><summary>Optional (${keys.optional.length})</summary><div class="grid">${optional}</div></details>` : "");
  }
  return `<div class="rule" data-sv-row="${esc(param)}">
    <div class="rule-head">
      <label class="f"><span>Parameter</span><input type="text" readonly value="${esc(param)}"></label>
      <label class="f"><span>Range</span><select data-sv="generator" data-sv-param="${esc(param)}">${options}</select></label>
      ${isFn ? `<label class="f"><span>Function <b>*</b></span><select data-sv="fn" data-sv-param="${esc(param)}">${fnOptions}</select></label>` : "<span></span>"}
    </div>
    ${valueProblems().filter(i => i.msg.includes(`'${param}'`)).map(i => `<p class="hint bad">${esc(i.msg.replace(/^Signal chain tests: /, ""))}</p>`).join("")}
    ${isFn && fname === "" ? `<p class="hint bad">Choose the function that generates ${esc(param)}'s values.</p>` : ""}
    ${unknownFn ? `<p class="hint bad">Unknown function ${esc(fname)}: available are ${esc(functionList().map(f => f.name).join(", "))}.</p>` : ""}
    ${body}</div>`;
}
function renderValueRules() {
  const box = document.getElementById("sc-values");
  if (!box) return;
  const ranges = state.signal_chain.ranges || {};
  const params = ruleParamNames();
  const stale = Object.keys(ranges).filter(p => !params.includes(p));       // an entry for a parameter that is gone: set to SDK cases to drop it
  const named = new Set([...params, ...stale].map(p => `'${p}'`));
  const loose = valueProblems().filter(i => ![...named].some(n => i.msg.includes(n)));
  box.innerHTML = `<p class="hint">No rule: SDK case values, else the descriptor's min/max/enum (bounds), else the default. The boundary profile always uses min/max/enum.</p>`
    + [...params, ...stale].map(param => ruleRow(param, ranges[param])).join("")
    + loose.map(i => `<p class="hint bad">${esc(i.msg.replace(/^Signal chain tests: /, ""))}</p>`).join("")
    + (params.length ? "" : `<p class="hint">Add parameters first.</p>`);
}
// The rule after another generator or function is picked: its dims always, max where it samples, the
// keys it shares, and the function for operator_specific
function ruleFor(name, old, fn) {
  const rule = {generator: name};
  if (name === OPERATOR_SPECIFIC) rule.function = fn ?? old.function ?? "";
  const keys = ruleKeys(rule);
  const keep = ["dims", ...(keys?.sampled ? ["max"] : []), ...(keys ? [...keys.needs, ...keys.optional] : [])];
  for (const k of keep) if (old[k] !== undefined) rule[k] = old[k];
  return rule;
}
function editRule(el) {
  const param = el.dataset.svParam, rule = state.signal_chain.ranges[param];
  if (!rule) return false;
  const text = el.value.trim();
  const set = (k, v) => { if (v === "") delete rule[k]; else rule[k] = parseJson(v); };
  switch (el.dataset.sv) {
    case "key": set(el.dataset.svName, text); break;
    case "max": set(el.dataset.sv, text); break;
    case "dims":
      rule.dims = {...(rule.dims || {})};
      if (text === "") delete rule.dims[el.dataset.svName]; else rule.dims[el.dataset.svName] = {choices: parseJson(text)};
      if (!Object.keys(rule.dims).length) delete rule.dims;
      break;
    default: return false;
  }
  return true;
}
const valuesBox = document.getElementById("sc-values");
valuesBox.addEventListener("input", e => {
  if (editRule(e.target)) refresh();
});
valuesBox.addEventListener("change", e => {
  const el = e.target, param = el.dataset.svParam, ranges = state.signal_chain.ranges ||= {};
  if (el.dataset.sv === "generator") {
    if (el.value === "") { delete ranges[param]; removedStarters.add(param); }
    else { ranges[param] = ruleFor(el.value, ranges[param] || {}); removedStarters.delete(param); }
  } else if (el.dataset.sv === "fn" && ranges[param]) {
    ranges[param] = ruleFor(OPERATOR_SPECIFIC, ranges[param], el.value.trim());
  } else return;
  renderValueRules();
  refresh();
});
// Conversions are the dtype converter's, the spectrum role the spectrum category's, the range fields the restricted range's:
// shown only then, and written only then (signalChainIntake)
function syncConversions() {
  const isDtype = state.signal_chain.category === "dtype_converter";
  document.getElementById("sc-conversions").classList.toggle("hidden", !isDtype);
  document.getElementById("sc-spectrum-role").classList.toggle("hidden", state.signal_chain.category !== "spectrum");
  document.getElementById("sc-range-fields").classList.toggle("hidden", !state.signal_chain.input_range?.on);
  if (isDtype) renderConversions();
}
// An imported conversions matrix becomes the list of unticked pairs among the supported dtypes (conv_off)
function ensureConvOff() {
  const sc = state.signal_chain;
  if (sc.conv_off) return;
  sc.conv_off = {};
  const given = sc.conversions && typeof sc.conversions === "object" ? sc.conversions : null;
  if (given && Object.keys(given).length) {
    const supported = supportedDtypes();
    for (const src of supported) {
      const off = supported.filter(dst => dst !== src && !(given[src] || []).includes(dst));
      if (off.length) sc.conv_off[src] = off;
    }
  }
  delete sc.conversions;
}
// Rows (source) and columns (destination) are the input's supported dtypes only; the diagonal is disabled (a no-op);
// every other pair is ticked unless the user unticked it
function renderConversions() {
  ensureConvOff();
  const supported = supportedDtypes(), off = state.signal_chain.conv_off;
  const grid = document.getElementById("sc-conv-grid");
  if (supported.length < 2) { grid.innerHTML = `<p class="hint">Choose at least two input data types to convert between.</p>`; return; }
  grid.innerHTML = `<table class="conv"><thead><tr><th>from \\ to</th>${supported.map(d => `<th>${esc(d)}</th>`).join("")}</tr></thead><tbody>${
    supported.map(src => `<tr><th>${esc(src)}</th>${supported.map(dst => src === dst
      ? `<td><input type="checkbox" disabled title="Same type: no conversion"></td>`
      : `<td><input type="checkbox" data-conv-in="${esc(src)}" data-conv-out="${esc(dst)}"${(off[src] || []).includes(dst) ? "" : " checked"}></td>`).join("")}</tr>`).join("")}</tbody></table>`;
}
document.getElementById("sc-conv-grid").addEventListener("change", e => {
  const el = e.target, src = el.dataset.convIn, dst = el.dataset.convOut;
  if (!src) return;
  ensureConvOff();
  const off = new Set(state.signal_chain.conv_off[src] || []);
  if (el.checked) off.delete(dst); else off.add(dst);
  if (off.size) state.signal_chain.conv_off[src] = [...off]; else delete state.signal_chain.conv_off[src];
  refresh();
});
// ---------- output: everything is generated by the server (POST /api/generate) ----------
let server = null;      // GET /api/info
let gen = null;         // the server's answer for the current fields (tisp_wrapper_registration_tool.form_result)
let tab = "overview";
let previewTimer = null;
const opName = () => state.info.name.trim() || "unnamed";
const TAB_FILES = {
  overview: () => gen?.node ? `data/output/${opName()}/tisp/TISP_${gen.node.comp}_overview.html` : "",
  intake: () => `data/output/${opName()}/operator_spec.json`, master: () => `data/output/${opName()}/${opName()}.json`,
  hpp: () => gen?.node ? `data/output/${opName()}/tisp/${gen.node.hppRel}` : "", cpp: () => gen?.node ? `data/output/${opName()}/tisp/${gen.node.cppRel}` : "",
  mak: () => gen?.node?.makRel ? `data/output/${opName()}/tisp/${gen.node.makRel}` : "",
};
function tabText(t) {
  if (t === "intake") { try { return intakeText(); } catch (e) { return "Could not build the operator spec: " + e.message; } }
  if (!gen || gen.problems.length || !gen.node) return null;
  if (t === "mak" && gen.node && !gen.node.mak) return "A makefile is generated for the custom library only (Info: SDK library custom).";
  return {master: gen.masterJson, hpp: gen.node?.hpp, cpp: gen.node?.cpp,
    overview: gen.node?.overview, mak: gen.node?.mak}[t] ?? null;
}
function showOutput() {
  document.querySelectorAll("#tabs button").forEach(b => b.classList.toggle("on", b.dataset.tab === tab));
  const pre = document.getElementById("py"), frame = document.getElementById("overview");
  const text = tabText(tab);
  const isOverview = tab === "overview" && text;
  frame.classList.toggle("hidden", !isOverview);
  pre.classList.toggle("hidden", !!isOverview);
  if (isOverview) { if (frame.srcdoc !== text) frame.srcdoc = text; }
  else pre.textContent = text ?? (gen ? "Fix the problems listed under Checks to generate this file." : "Generating…");
  document.getElementById("spec-path").textContent = (TAB_FILES[tab]() || "")
    + (gen?.formatted && (tab === "hpp" || tab === "cpp") ? " · clang-formatted" : "");
}
function renderGenMessages() {
  const box = document.getElementById("gen-msgs");
  if (!gen) { box.innerHTML = ""; return; }
  const msgs = [];
  for (const w of gen.warnings || []) msgs.push(["warn", `Warning: ${w.msg}`]);
  for (const m of gen.pending || []) msgs.push(["info", `Master JSON still needs: ${m}`]);
  for (const m of gen.notes || []) msgs.push(["info", `TISP node: ${m}`]);
  if (gen.className && !gen.problems.length) msgs.unshift(["ok", `Generates ${gen.className} and its master JSON.`]);
  box.innerHTML = msgs.map(([k, m]) => `<div class="msg ${k}">${esc(m)}</div>`).join("");
}
async function api(path, body) {
  const r = await fetch(path, body ? {method: "POST", headers: {"Content-Type": "application/json"}, body: JSON.stringify(body)} : {});
  if (!r.ok) throw new Error(`HTTP ${r.status}`);
  return r.json();
}
function schedulePreview() {
  clearTimeout(previewTimer);
  previewTimer = setTimeout(runPreview, 120);
}
let previewSeq = 0;     // the latest preview: an older answer is dropped
async function runPreview() {
  const seq = ++previewSeq;
  let result;
  try {
    result = await api("/api/generate", {intake: buildIntake()});
    if (!result.ok) result = {problems: [{msg: result.error, field: null}], notes: [], pending: []};
  } catch (e) {
    result = {problems: [{msg: `The generator is not reachable (${e.message}): start it with ${serveCmd}`, field: null}],
      notes: [], pending: []};
  }
  if (seq !== previewSeq) return;
  gen = result;
  if (result.upgradedCode) {     // an older draft's code, in the current fields and names (Global definitions,
    const u = result.upgradedCode;  // <Node>BuildParams): the boxes take it
    for (const k of ["includes", "construction_code", "execute_code", "apply_params_code"]) state.code[k] = u[k] ?? "";
    delete state.code.global_definition;
    persist();
    render();
  }
  codePlaceholders();
  applyDerived(result.derived);
  renderIssues(gen.problems);
  renderGenMessages();
  showOutput();
}
// The values the server derives: a circular state's size and alignment, a custom state's Height and Width, the
// default includes and a multi-stream output's stream list. Written into their boxes unless one is being edited.
function applyDerived(d) {
  const before = JSON.stringify(derived.streamList ?? null);
  const dimsBefore = JSON.stringify(derived.valueDims ?? null);
  const autoAxesBefore = derived.autoAxes ?? null;
  derived = d || {};
  const starters = addStarterRules();
  if ((starters || JSON.stringify(derived.valueDims ?? null) !== dimsBefore) &&
      !document.getElementById("sc-values").contains(document.activeElement)) {
    renderValueRules();
  }
  const put = (k, v) => {
    const el = document.querySelector(`[data-k="${k}"]`);
    if (el && document.activeElement !== el && v !== undefined) el.value = v;
  };
  (derived.states || []).forEach((ds, k) => {
    const st = state.states[k];
    if (!st) return;
    if (!st.custom && st.circular) {
      st.size = String(ds.size ?? "");
      st.alignment = String(ds.alignment ?? "") || SOC_ALIGNMENT;
      put(`states.${k}.size`, st.size);
      put(`states.${k}.alignment`, st.alignment);
    } else if (st.custom && ds.shape) {
      [st.rows, st.cols] = ds.shape;
      put(`states.${k}.rows`, st.rows);
      put(`states.${k}.cols`, st.cols);
    }
  });
  renderIncludes();
  const autoBefore = JSON.stringify(autoAxesBefore);
  if (JSON.stringify(derived.autoAxes ?? null) !== autoBefore && !document.getElementById("sec-axes").contains(document.activeElement)) {
    renderAxes();
  }
  const row = document.getElementById("stream-list-row");
  if (row && JSON.stringify(derived.streamList ?? null) !== before) row.outerHTML = streamListRows();
}
document.getElementById("tabs").onclick = e => {
  const b = e.target.closest("[data-tab]");
  if (!b) return;
  tab = b.dataset.tab;
  showOutput();
};

// ---------- events ----------
const form = document.getElementById("form");

// ---------- Conditional disable (a scalar parameter's gui.conditional_disable) ----------
// p.cond is a list of entries {values: [text], targets: [parameter names]}; the Operator Spec gets one
// {when_value, disable_params} (a list of them when there are several); nothing when empty.
const INT_RANGES = {
  int8_t: [-128, 127], uint8_t: [0, 255],
  int16_t: [-32768, 32767], uint16_t: [0, 65535],
  int32_t: [-2147483648, 2147483647], uint32_t: [0, 4294967295],
  int64_t: [-9223372036854775808, 9223372036854775807], uint64_t: [0, 18446744073709551615],
};
// A Config or Runtime scalar parameter (not a codegen value, array or variadic count)
const cdEligible = p => !p.codegen && !isArray(p) && !p.is_variadic_count && (state.build.includes(p) || state.runtime.includes(p));
const cdNames = () => [...state.build, ...state.runtime].map(q => String(q.name ?? "").trim()).filter(Boolean);
// The trigger values the parameter offers: its choices' keys (0 and 1 for a bool); null when typed
function cdChoiceKeys(p) {
  if (hasChoices(p) && String(p.choices ?? "").trim()) { const pairs = parseChoices(p.choices); if (pairs) return pairs.map(([k]) => k); }
  return p.type === "bool" ? ["0", "1"] : null;
}
// A whole number is written as a number, unless the imported descriptor wrote it as text ("2": e.strs)
const cdValueOut = (t, e) => (isInt(t) && !(e?.strs || {})[String(t).trim()] ? parseInt(t, 10) : String(t).trim());
const cdEntryOut = e => ({when_value: e.values.length === 1 ? cdValueOut(e.values[0], e) : e.values.map(v => cdValueOut(v, e)), disable_params: [...e.targets]});
// The spec's conditional_disable for p (undefined when none); targets that no longer exist are dropped
function cdIntake(p) {
  if (!cdEligible(p)) return undefined;
  const names = new Set(cdNames());
  const entries = (p.cond || []).map(e => ({values: (e.values || []).map(v => String(v).trim()).filter(Boolean), targets: (e.targets || []).filter(t => names.has(t)), strs: e.strs}))
    .filter(e => e.values.length || e.targets.length);
  if (!entries.length) return undefined;
  return entries.length === 1 ? cdEntryOut(entries[0]) : entries.map(cdEntryOut);
}
// An imported descriptor's conditional_disable (a dict or a list of them) as form entries
function cdFromSpec(cd) {
  return (Array.isArray(cd) ? cd : cd && typeof cd === "object" ? [cd] : []).filter(e => e && typeof e === "object").map(e => ({
    values: [].concat(e.when_value ?? []).map(v => String(v)),
    strs: Object.fromEntries([].concat(e.when_value ?? []).filter(v => typeof v === "string").map(v => [v.trim(), true])),
    targets: [].concat(e.disable_params ?? []).map(String)}));
}
// The back end's checks (_check_conditional_disable), at the parameter's conditional_disable field
function cdProblems() {
  const out = [], names = new Set(cdNames());
  for (const kind of ["build", "runtime"]) state[kind].forEach((p, n) => {
    if (!(p.cond || []).length) return;
    const field = `${kind === "build" ? "build_time_params" : "runtime_params"}.${n}.conditional_disable`;
    const where = `${String(p.name ?? "").trim() || `${kind} parameter ${n + 1}`}: conditional disable`;
    const err = m => out.push({msg: `${where} ${m}`, field});
    const keys = cdChoiceKeys(p), seen = [];
    for (const e of p.cond) {
      const values = (e.values || []).map(v => String(v).trim()).filter(Boolean), targets = e.targets || [];
      if (!values.length) err("needs a value to trigger on");
      for (const v of values) {
        if (seen.includes(v)) err(`value ${v} is given twice`);
        seen.push(v);
        if (keys) { if (!keys.includes(v) && !(p.type === "bool" && ["true", "false"].includes(v))) err(`value ${v} is not one of its choices (${keys.join(", ")})`); continue; }
        if (!isNum(v)) { err(`value ${v} must be a number for ${p.type}`); continue; }
        const num = parseFloat(v);
        if (!isFloatOrTpl(p) && !Number.isInteger(num)) err(`value ${v} must be a whole number for ${p.type}`);
        else if (INT_RANGES[p.type] && candTypes(p).length === 1 && !(INT_RANGES[p.type][0] <= num && num <= INT_RANGES[p.type][1])) err(`value ${v} is outside ${p.type}`);
        else if ((isNum(p.min) && num < parseFloat(p.min)) || (isNum(p.max) && num > parseFloat(p.max))) err(`value ${v} is outside its range ${p.min || "-"} to ${p.max || "-"}`);
      }
      if (!targets.length) err("needs a list of parameters to disable");
      if (targets.includes(String(p.name ?? "").trim())) err("cannot disable itself");
      if (new Set(targets).size !== targets.length) err("lists a parameter twice");
      for (const t of targets) if (!names.has(t)) err(`names ${t}, which is not a parameter`);
    }
  });
  return out;
}
// The editor inside a parameter's row; options follow the parameters' names and the parameter's choices
function cdHtml(kind, n, p) {
  if (!cdEligible(p)) return "";
  const names = new Set(cdNames()), me = String(p.name ?? "").trim();
  const others = [...new Set(cdNames())].filter(t => t !== me);
  p.cond = p.cond || [];
  for (const e of p.cond) e.targets = (e.targets || []).filter(t => names.has(t));    // drop names that no longer exist
  const keys = cdChoiceKeys(p), pairs = hasChoices(p) && parseChoices(p.choices);
  const label = k => { const l = pairs && pairs.find(([a]) => a === k); return l && l[1] && l[1] !== k ? `${k} (${l[1]})` : k; };
  const entries = p.cond.map((e, i) => {
    const at = `${kind}.${n}.${i}`, vals = e.values || [];
    const valueBox = keys
      ? `<div class="f wide"><span class="lbl">When value is</span><div class="cd-list">${[...keys, ...vals.filter(v => !keys.includes(v))].map(k =>
          `<label class="chk"><input type="checkbox" data-cd-val="${at}" value="${esc(k)}"${vals.includes(k) ? " checked" : ""}> ${esc(label(k))}${keys.includes(k) ? "" : " (not a choice)"}</label>`).join("")}</div></div>`
      : `<label class="f wide"><span>When value is</span><input type="text" data-cd-text="${at}" value="${esc(vals.join(", "))}" placeholder="${isNum(p.min) ? esc(p.min) : "1"}  (comma separated)"></label>`;
    return `<div class="cd-entry"><div class="cd-head"><b>Entry ${i + 1}</b><span class="spacer"></span><button type="button" class="small" data-cd-del="${at}">Remove</button></div>${valueBox}
      <div class="f wide"><span class="lbl">Disable these parameters</span><div class="cd-list">${others.length ? others.map(t =>
        `<label class="chk"><input type="checkbox" data-cd-tgt="${at}" value="${esc(t)}"${(e.targets || []).includes(t) ? " checked" : ""}> ${esc(t)}</label>`).join("") : "<i>no other parameters</i>"}</div></div></div>`;
  }).join("");
  return `<div class="f wide cd" data-field="${kind}.${n}.conditional_disable" title="Optional: when this parameter has one of the given values, the GUI disables the chosen parameters">
    <span class="lbl">Conditional disable</span>${entries}<div><button type="button" class="small" data-cd-add="${kind}.${n}">Add conditional disable</button></div></div>`;
}
// Re-draw only the editors (a name or choice changed elsewhere), keeping the rest of the form as it is
function renderCd() {
  document.querySelectorAll("[data-cd-box]").forEach(box => {
    const [kind, n] = box.dataset.cdBox.split("."), p = state[kind]?.[+n];
    if (p) box.innerHTML = cdHtml(kind, +n, p);
  });
}
const cdEntry = at => { const [kind, n, i] = at.split("."); return [state[kind][+n], state[kind][+n].cond[+i]]; };
form.addEventListener("submit", e => e.preventDefault());
form.addEventListener("click", e => {
  const axAdd = e.target.closest("[data-ax-add]"), axDel = e.target.closest("[data-ax-del]");
  if (axAdd || axDel) {
    if (axAdd) state.shape_helpers[axAdd.dataset.axAdd].push({k: "", v: ""});
    else { const [kind, i] = axDel.dataset.axDel.split("."); state.shape_helpers[kind].splice(+i, 1); }
    render();
    return;
  }
  const dmAdd = e.target.closest("[data-dm-add]"), dmDel = e.target.closest("[data-dm-del]");
  if (dmAdd || dmDel) {
    const [kind, n, , i] = (dmAdd ? dmAdd.dataset.dmAdd : dmDel.dataset.dmDel).split(".");
    const d = state[kind][+n].dtm;
    if (dmAdd) d.rows.push({k: "", v: "int32"}); else d.rows.splice(+i, 1);
    render();
    return;
  }
  const add = e.target.closest("[data-cd-add]"), del = e.target.closest("[data-cd-del]");
  if (add) { const [kind, n] = add.dataset.cdAdd.split("."); (state[kind][+n].cond ||= []).push({values: [], targets: []}); renderCd(); refresh(); }
  else if (del) { const [kind, n, i] = del.dataset.cdDel.split("."); state[kind][+n].cond.splice(+i, 1); renderCd(); refresh(); }
});
form.addEventListener("input", e => {
  const t = e.target.dataset?.cdText;
  if (t === undefined) return;
  cdEntry(t)[1].values = e.target.value.split(",").map(x => x.trim()).filter(Boolean);
  refresh();
});
form.addEventListener("change", e => {
  const el = e.target, d = el.dataset || {};
  if (d.cdVal !== undefined || d.cdTgt !== undefined) {
    const entry = cdEntry(d.cdVal ?? d.cdTgt)[1], k = d.cdVal !== undefined ? "values" : "targets";
    const set = new Set(entry[k]); el.checked ? set.add(el.value) : set.delete(el.value);
    if (k === "values") { const order = [...el.closest(".cd-list").querySelectorAll("input")].map(x => x.value); entry.values = order.filter(v => set.has(v)); }
    else entry.targets = cdNames().filter(v => set.has(v));
    refresh();
  } else if (/^(build|runtime)\.\d+\.(name|choices|min|max|gui_widget|type)$/.test(d.k ?? "")) { renderCd(); refresh(); }
});
document.getElementById("includes").addEventListener("input", e => {
  // Kept only while it differs from the default, so the default follows the name and libraries
  state.code.includes = e.target.value.trim() === includesDefault().trim() ? "" : e.target.value;
  document.getElementById("includes-reset").classList.toggle("hidden", !state.code.includes);
  refresh();
});
document.getElementById("includes").addEventListener("blur", renderIncludes);
document.getElementById("includes-reset").addEventListener("click", () => {
  state.code.includes = "";
  renderIncludes();
  refresh();
});
document.getElementById("gui-group").addEventListener("change", e => {
  newGroup = e.target.value === NEW_GROUP;
  state.gui.group = newGroup ? "" : e.target.value;
  render();
  if (newGroup) document.querySelector("#gui-group-new input").focus();
  refresh();
});
form.addEventListener("input", e => {
  const el = e.target;
  // A pitch typed as the Width box's name over the element size is the default row (dim1)
  const pk = el.dataset?.k?.match(/^(inputs|outputs)\.(\d+)\.pitch_formula$/);
  const val = pk ? typedPitch(pk[1], +pk[2], state[pk[1]][+pk[2]], el.value) : el.value;
  // A later port's formula is its own once edited (the default follows its axes until then)
  const pf = el.dataset?.k?.match(/^(inputs|outputs)\.([1-9]\d*)\.(size|pitch)_formula$/);
  if (pf) {
    const port = state[pf[1]][+pf[2]];
    const dflt = pf[1] === "inputs" ? (pf[3] === "size" ? helperInSizeFormula(port) : helperInPitchFormula(port))
      : (pf[3] === "size" ? helperOutSizeFormula(+pf[2], port) : helperOutPitchFormula(+pf[2], port));
    port[`${pf[3]}_formula_custom`] = !!val.trim() && val.trim() !== dflt;
  }
  const refSel = el.dataset?.k?.match(/^outputs\.(\d+)\.same_as_input_select$/);
  if (refSel) {         // Same shape as Input k: true is Input 1, k the other inputs (the intake's same_as_input)
    const o = state.outputs[+refSel[1]], k = parseInt(el.value, 10);
    o.same_as_input = k > 1 ? k : true;
    renderOutputs();
    refresh();
  } else if (el.dataset.k) {
    setPath(el.dataset.k, val);
    if (!/_formula$/.test(el.dataset.k)) syncDefaultFormulas();
    if (el.dataset.s) render();
    else if (/^outputs\.\d+\.dtype_parameter$/.test(el.dataset.k)) renderOutputs();   // the output names it
    else {
      const bk = el.dataset.k.match(/^build\.(\d+)\.name$/);
      if (bk) {
        const bp = state.build[+bk[1]];
        if (bp && bp.is_variadic_count === "inputs" && state.inputs[0]) {
          state.inputs[0].count_param = el.value.trim();
          renderInputs();
        } else if (bp && bp.is_variadic_count === "outputs" && state.outputs[0]) {
          state.outputs[0].count_param = el.value.trim();
          renderOutputs();
        }
      }
      if (el.dataset.k.startsWith("inputs.0.")) {
        const in0 = state.inputs[0];
        if (el.dataset.k === "inputs.0.size_formula") {
          const isStd = sameText(el.value, helperInSizeFormula(in0));
          in0.size_formula_custom = el.value.trim().length > 0 && !isStd;
        } else if (el.dataset.k === "inputs.0.pitch_formula") {
          const isStd = sameText(val, helperInPitchFormula(in0));
          in0.pitch_formula_custom = val.trim().length > 0 && !isStd;
        } else {
          if (!in0.size_formula_custom) {
            in0.size_formula = helperInSizeFormula(in0);
            const inpSizeEl = document.querySelector('[data-k="inputs.0.size_formula"]');
            if (inpSizeEl) inpSizeEl.value = in0.size_formula;
          }
          if (!in0.pitch_formula_custom) {
            in0.pitch_formula = helperInPitchFormula(in0);
            const inpPitchEl = document.querySelector('[data-k="inputs.0.pitch_formula"]');
            if (inpPitchEl) inpPitchEl.value = shownPitch("inputs", 0, in0, in0.pitch_formula);
          }
          const out0 = state.outputs[0];
          if (out0 && out0.same_as_input) {
            if (!out0.size_formula_custom) out0.size_formula = helperOutSizeFormula(0, out0, in0);
            if (!out0.pitch_formula_custom) out0.pitch_formula = helperOutPitchFormula(0, out0, in0);
          }
        }
        const inpSizeEl = document.querySelector('[data-k="inputs.0.size_formula"]');
        const inpPitchEl = document.querySelector('[data-k="inputs.0.pitch_formula"]');
        if (inpSizeEl) inpSizeEl.placeholder = helperInSizeFormula(in0);
        if (inpPitchEl) inpPitchEl.placeholder = shownPitch("inputs", 0, in0, helperInPitchFormula(in0));
        renderOutputs();
      }
      if (el.dataset.k.startsWith("outputs.0.")) {
        const out0 = state.outputs[0];
        const src = out0.same_as_input ? state.inputs[0] : out0;
        const ch = src?.channels, smp = src?.block_size;
        if (el.dataset.k === "outputs.0.size_formula") {
          const isStd = sameText(el.value, helperOutSizeFormula(0, out0, state.inputs[0]));
          out0.size_formula_custom = el.value.trim().length > 0 && !isStd;
        } else if (el.dataset.k === "outputs.0.pitch_formula") {
          const isStd = sameText(val, helperOutPitchFormula(0, out0, state.inputs[0]));
          out0.pitch_formula_custom = val.trim().length > 0 && !isStd;
        } else if (!out0.same_as_input) {
          if (!out0.size_formula_custom) {
            out0.size_formula = helperOutSizeFormula(0, out0, state.inputs[0]);
            const outSizeEl = document.querySelector('[data-k="outputs.0.size_formula"]');
            if (outSizeEl) outSizeEl.value = out0.size_formula;
          }
          if (!out0.pitch_formula_custom) {
            out0.pitch_formula = helperOutPitchFormula(0, out0, state.inputs[0]);
            const outPitchEl = document.querySelector('[data-k="outputs.0.pitch_formula"]');
            if (outPitchEl) outPitchEl.value = shownPitch("outputs", 0, out0, out0.pitch_formula);
          }
        }
        const outSizeEl = document.querySelector('[data-k="outputs.0.size_formula"]');
        const outPitchEl = document.querySelector('[data-k="outputs.0.pitch_formula"]');
        if (outSizeEl) outSizeEl.placeholder = helperOutSizeFormula(0, out0, state.inputs[0]);
        if (outPitchEl) outPitchEl.placeholder = shownPitch("outputs", 0, out0, helperOutPitchFormula(0, out0, state.inputs[0]));
      }
      const stDim = el.dataset.k?.match(/^states\.(\d+)\.(rows|cols)$/);
      if (stDim) {
        const idx = +stDim[1];
        const st = state.states[idx];
        updateStateFormulas(st);
        const sizeEl = document.querySelector(`[data-k="states.${idx}.size"]`);
        const alignEl = document.querySelector(`[data-k="states.${idx}.alignment"]`);
        if (sizeEl) sizeEl.value = st.size;
        if (alignEl) alignEl.value = st.alignment;
        syncCircularMode();
      }
      // A custom size's Height and Width come back with the preview (applyDerived)
      if (/^states\.\d+\.size$/.test(el.dataset.k ?? "")) syncCircularMode();
      refresh();
    }
  }
});
form.addEventListener("blur", e => {
  const el = e.target;
  if (!el?.dataset?.k) return;
  const m = el.dataset.k.match(/^(inputs|outputs)\.(\d+)\.(size_formula|pitch_formula)$/);
  if (m) {
    const side = m[1], n = +m[2], field = m[3];
    const port = state[side][n];
    if (!el.value.trim()) {
      port[field + "_custom"] = false;
      const helper = field === "size_formula"
        ? (side === "inputs" ? helperInSizeFormula(port) : helperOutSizeFormula(n, port))
        : (side === "inputs" ? helperInPitchFormula(port) : helperOutPitchFormula(n, port));
      port[field] = helper;
      el.value = field === "pitch_formula" ? shownPitch(side, n, port, helper) : helper;
      refresh();
    }
  }
}, true);
form.addEventListener("change", e => {
  const el = e.target;
  if (el.dataset.kind) {        // Kind: the array / codegen flags it stands for
    const p = getPath(el.dataset.kind);
    Object.assign(p, {array: el.value === "array", codegen: el.value === "constant"});
    render();
    return;
  }
  if (/^outputs\.\d+\.dtype_choices$/.test(el.dataset.k ?? "")) render();   // the default's options follow the choices
  else if (el.dataset.customFormula !== undefined) {      // a port's Custom formula box: ticked == the *_formula_custom flags
    const [side, n] = el.dataset.customFormula.split(".");
    const port = state[side][+n];
    port.formula_edit = el.checked;
    port.size_formula_custom = port.pitch_formula_custom = el.checked;   // ON keeps the derived values to edit from
    if (!el.checked) syncDefaultFormulas();  // OFF restores the derived defaults
    port.ui_details = true;
    render();
  } else if (el.dataset.customShape !== undefined) {         // a port's Custom shape box
    const [side, n] = el.dataset.customShape.split(".");
    state[side][+n].custom_shape = el.checked;      // ON keeps the values; OFF returns to the defaults (applyShapes)
    applyShapes();
    syncDefaultFormulas();
    render();
  } else if (el.dataset.portLayout !== undefined) {
    const [side, n] = el.dataset.portLayout.split(".");
    const port = state[side]?.[+n];
    if (port) {
      if (el.value === "fixed") {
        if (side === "outputs" && port.same_as_input) sameAsInputOff(port, refInput(port));
        port.dims = true;
      } else {
        port.dims = false;
        state.info.view_layout = el.value;
      }
    }
    render();
  } else if (el.dataset.bool) {
    setPath(el.dataset.bool, el.checked);
    const m = el.dataset.bool.match(/^outputs\.(\d+)\.same_as_input$/);
    if (el.dataset.bool === "inplace") {
      enforceInplace();
      render();
    } else if (m) {
      const o = state.outputs[+m[1]], in0 = state.inputs[0] || newInput();
      if (!el.checked) {
        // Start from the input's shape and types; the user edits what differs.
        if (!String(o.channels).trim() || o.channels === "same") o.channels = inAxes()[0];
        if (!String(o.block_size).trim() || o.block_size === "same") o.block_size = inAxes()[1];
        for (const k of ["channels", "block_size"]) o[k + "_fixed"] = isFixed(o[k]);
        o.custom_shape = true;
      }
      if (!o.size_formula_custom) o.size_formula = helperOutSizeFormula(+m[1], o, in0);
      if (!o.pitch_formula_custom) o.pitch_formula = helperOutPitchFormula(+m[1], o, in0);
    } else if (el.dataset.bool === "inputs.0.variadic") {
      const in0 = state.inputs[0];
      if (el.checked) {
        if (!in0.stream_axis) in0.stream_axis = "channels";
        if (in0.stream_axis) in0[AXIS_FIELD[in0.stream_axis] + "_fixed"] = false;
        const countName = in0.count_param || "num_inputs";
        in0.count_param = countName;
        if (!state.build.some(p => p.is_variadic_count === "inputs" || p.name === countName)) {
          state.build.unshift({
            name: countName, display_name: COUNT_NAMES.inputs, type: "int32_t", array: false, size: "", value: "2",
            min: "2", max: "8", step: "", gui_widget: "textbox",
            tooltip: "Number of input streams (2 to 8). TVM sets this automatically from connected inputs.",
            choices: "", is_variadic_count: "inputs"
          });
        }
        const o = state.outputs[0];
        if (o) {          // Same shape as Input 1 does not apply to several input streams
          o._prev_same_as_input = o.same_as_input;
          o._prev_channels = o.channels;
          o._prev_channels_fixed = o.channels_fixed;
          o._prev_block_size = o.block_size;
          o._prev_block_size_fixed = o.block_size_fixed;
          o._prev_size_formula = o.size_formula;
          o._prev_pitch_formula = o.pitch_formula;
          o.same_as_input = false;
          o.custom_shape = undefined;
          o.channels = in0.stream_axis === "channels" ? "sum" : inAxes()[0];
          o.channels_fixed = false;
          o.block_size = in0.stream_axis === "samples" ? "sum" : inAxes()[1];
          o.block_size_fixed = false;
          if (!o.size_formula_custom) o.size_formula = helperOutSizeFormula(0, o, in0);
          if (!o.pitch_formula_custom) o.pitch_formula = helperOutPitchFormula(0, o, in0);
        }
      } else {
        in0.stream_axis = "";
        state.build = state.build.filter(p => !(p.is_variadic_count === "inputs" || p.name === in0.count_param));
        delete in0.count_param;
        restoreOutputFromVariadic();
      }
    } else if (el.dataset.bool.match(/^outputs\.(\d+)\.variadic$/)) {
      const n = +el.dataset.bool.match(/^outputs\.(\d+)\.variadic$/)[1];
      const o = state.outputs[n];
      if (el.checked) {
        o.same_as_input = false;
        o.split_axis = o.split_axis || "channels";
        const countName = o.count_param || "num_outputs";
        o.count_param = countName;
        if (!state.build.some(p => p.is_variadic_count === "outputs" || p.name === countName)) {
          state.build.unshift({
            name: countName, display_name: COUNT_NAMES.outputs, type: "int32_t", array: false, size: "", value: "2",
            min: "2", max: "8", step: "", gui_widget: "textbox",
            tooltip: "Number of output streams (2 to 8). TVM sets this automatically from connected output streams.",
            choices: "", is_variadic_count: "outputs"
          });
        }
      } else {
        o.same_as_input = true;
        state.build = state.build.filter(p => !(p.is_variadic_count === "outputs" || p.name === o.count_param));
        delete o.count_param;
      }
    } else if (el.dataset.bool.match(/^states\.(\d+)\.always_circular$/)) {
      const idx = +el.dataset.bool.match(/^states\.(\d+)\.always_circular$/)[1];
      const st = state.states[idx];
      updateStateFormulas(st);
      syncCircularMode();
    } else if (el.dataset.bool.match(/^states\.(\d+)\.custom$/)) {
      // Unticked: generated from the dimensions again; ticked: the formulas as they are, now editable
      const st = state.states[+el.dataset.bool.match(/^states\.(\d+)\.custom$/)[1]];
      if (!el.checked) updateStateFormulas(st);
      else Object.assign(st, {circular: false, always_circular: false});
      syncCircularMode();
    }
    render();
  } else if (el.dataset.list) {
    const list = getPath(el.dataset.list);
    const next = el.checked ? [...new Set([...list, el.value])] : list.filter(x => x !== el.value);
    const order = el.dataset.list === "info.layouts" ? LAYOUTS : el.dataset.list === "info.devices" ? DEVICES : DTYPES;
    setPath(el.dataset.list, order.filter(x => next.includes(x)));
    if (el.dataset.list === "info.layouts" && !state.info.layouts.includes(state.info.default_layout))
      state.info.default_layout = state.info.layouts[0] || "interleaved";
    render();
  } else if (el.tagName === "SELECT" && el.dataset.k) {
    const osrc = el.dataset.k.match(/^outputs\.(\d+)\.dtype_source$/);
    if (osrc) { setOutputSource(+osrc[1], el.value); render(); return; }
    setPath(el.dataset.k, el.value);
    const rel = el.dataset.k.match(/^outputs\.(\d+)\.dtype_relation$/);
    if (rel) {      // the generated formulas follow the element size: dtype_size, or out_dtype_size
      const o = state.outputs[+rel[1]];
      fillDtypeChoices(o);
      if (!o.size_formula_custom) o.size_formula = helperOutSizeFormula(+rel[1], o, state.inputs[0]);
      if (!o.pitch_formula_custom) o.pitch_formula = helperOutPitchFormula(+rel[1], o, state.inputs[0]);
      render();
    }
    if (el.dataset.k === "inputs.0.stream_axis") {
      const in0 = state.inputs[0], o = state.outputs[0];
      if (el.value) {
        in0[AXIS_FIELD[el.value] + "_fixed"] = false;
      }
      if (o) {
        o.same_as_input = false;
        o.custom_shape = undefined;
        o.channels = el.value === "channels" ? "sum" : inAxes()[0];
        o.channels_fixed = false;
        o.block_size = el.value === "samples" ? "sum" : inAxes()[1];
        o.block_size_fixed = false;
        if (!o.size_formula_custom) o.size_formula = helperOutSizeFormula(0, o, in0);
        if (!o.pitch_formula_custom) o.pitch_formula = helperOutPitchFormula(0, o, in0);
      }
    }
    render();
  }
});
form.addEventListener("submit", e => e.preventDefault());
form.addEventListener("click", e => {
  const circBtn = e.target.closest("[data-circular-btn]");
  if (circBtn) {
    const idx = +circBtn.dataset.circularBtn;
    const st = state.states[idx];
    st.circular = !st.circular;
    if (st.circular) st.always_circular = false;
    updateStateFormulas(st);
    syncCircularMode();
    render();
    refresh();
    return;
  }
  const add = e.target.closest("[data-add]"), del = e.target.closest("[data-del]");
  if (add) {
    const k = add.dataset.add;
    state[k].push({inputs: newInput, outputs: newOutput, states: newState, build: newParam, runtime: newParam}[k]());
    if (k === "outputs" && varIn()) sameAsInputOff(state.outputs[state.outputs.length - 1], state.inputs[0]);
    else if (k === "outputs" && !state.inputs.length) outputWithoutInputs(state.outputs[state.outputs.length - 1]);
    render();
  } else if (del) {
    const [k, n] = del.dataset.del.split(".");
    const item = state[k][+n];
    if (k === "build" && item?.is_variadic_count === "inputs" && state.inputs[0]) {
      state.inputs[0].variadic = false;
      state.inputs[0].stream_axis = "";
      delete state.inputs[0].count_param;
      restoreOutputFromVariadic();
    } else if (k === "build" && item?.is_variadic_count === "outputs" && state.outputs[0]) {
      state.outputs[0].variadic = false;
      delete state.outputs[0].count_param;
    }
    if (k === "inputs") removeInputSources(+n);
    if (k === "outputs") removeOutputSources(+n);
    state[k].splice(+n, 1);
    if (k === "inputs" && !state.inputs.length) for (const o of state.outputs) outputWithoutInputs(o, item);   // no input left to match
    render();
  }
});

// ---------- Formula autocomplete popup (Ctrl+Space / typing) ----------
function formulaNames() {
  const out = [];
  const [d0, d1] = dimOrder();                      // the height and width axes of the layout
  const axisWord = {channels: "channels count", block_size: "samples count"};
  // every port's height and width names (as the boxes show them), one entry per name listing the ports using it
  const axisNames = new Map();
  const addAxis = (name, label) => { if (!axisNames.has(name)) axisNames.set(name, []); axisNames.get(name).push(label); };
  const portAxes = (port, ref) => [[d0, axisName(ref[d0], AXIS_DEFAULT[d0])], [d1, axisName(ref[d1], AXIS_DEFAULT[d1])]];
  state.inputs.forEach((p, n) => portAxes(p, p).forEach(([k, name], i) => addAxis(name, `Input ${n + 1} ${i ? "width" : "height"} (${axisWord[k]})`)));
  state.outputs.forEach((o, n) => {
    const ref = o.same_as_input ? refInput(o) : o;
    portAxes(o, ref).forEach(([k, name], i) => addAxis(name, `Output ${n + 1} ${i ? "width" : "height"} (${axisWord[k]})`));
  });
  if (!state.inputs.length) for (const k of ["channels", "block_size"]) addAxis(AXIS_DEFAULT[k], axisWord[k]);
  out.push(
    ["dim0", "Input 1 height: rows (samples if interleaved, channels if planar)"],
    ["dim1", "Input 1 width: row length (channels if interleaved, samples if planar)"],
    ["out_dim0", "Output 1 height (rows)"],
    ["out_dim1", "Output 1 width (row length)"],
    ["dtype_size", "Input element byte size (2 for int16, 4 for float32/int32, 8 for float64)"],
    ["out_dtype_size", "Output element byte size"],
    ...state.inputs.slice(1).map((_, i) => [`in${i + 1}_dtype_size`, `Element byte size of what Input ${i + 2} receives (its own template type)`]),
    ...[...axisNames].map(([name, labels]) => [name, labels.join(", ")]),
    ["soc_alignment", "The SoC's buffer alignment in bytes (32 on AM62D and AM275)"],
    ["soc_circular_alignment", "The SoC's smallest circular buffer block in bytes (512); size and align a circular buffer max(soc_circular_alignment, pow2_ceil(bytes))"],
    ["vec_ele_count", "Elements per vector fetch: pad a dimension with align_up(dim0, vec_ele_count)"],
    ["vec_size_bytes", "SIMD vector width in bytes"],
    ["is_interleaved", "1 when the node runs interleaved, 0 when planar (size by layout: a if is_interleaved else b)"]
  );
  if (state.outputs.length === 1) out.push(["input_pitch", "Output pitch only: the input's planned row stride"]);
  if (state.inputs[0]?.variadic) {
    const name = state.inputs[0].count_param || "num_inputs";
    out.push([name, "Number of input streams (2 to 8)"]);
  }
  if (state.outputs[0]?.variadic) {
    const name = state.outputs[0].count_param || "num_outputs";
    out.push([name, "Number of output streams (2 to 8)"]);
  }
  state.build.forEach(p => { if (p.name?.trim()) out.push([p.name.trim(), `Config parameter ${p.name}`]); });
  state.runtime.forEach(p => { if (p.name?.trim()) out.push([p.name.trim(), `Runtime parameter ${p.name}`]); });
  return out.map(([name, desc]) => ({ name, desc, insert: name })).concat(
    FORMULA_FUNCS.map(f => ({ name: f.name, desc: f.usage, insert: `${f.name}(` })),
    { name: "if … else", desc: "val if cond else other", insert: "if " }
  );
}

const isFormulaField = k => Boolean(k && (
  /^(inputs|outputs)\.\d+\.(size_formula|pitch_formula)$/.test(k) ||
  k === "scratch.size" ||
  /^states\.\d+\.(size|alignment|rows|cols)$/.test(k) ||
  (/^build\.\d+\.value$/.test(k) && !!state.build[+k.split(".")[1]]?.codegen) ||
  /^(build|runtime)\.\d+\.size$/.test(k)
));

const acBox = document.createElement("div");
acBox.className = "ac hide";
document.body.appendChild(acBox);
let acItems = [], acAt = 0, acTarget = null;

function acClose() {
  acBox.classList.add("hide");
  acItems = [];
  acTarget = null;
}

function acPaint() {
  acBox.innerHTML = "";
  if (!acItems.length) { acBox.classList.add("hide"); return; }
  acItems.forEach((it, i) => {
    const row = document.createElement("div");
    if (i === acAt) row.className = "on";
    const b = document.createElement("b");
    b.textContent = it.name;
    const d = document.createElement("span");
    d.textContent = it.desc;
    row.append(b, d);
    row.addEventListener("mousedown", e => {
      e.preventDefault();
      acAccept(i);
    });
    acBox.appendChild(row);
  });
  acBox.classList.remove("hide");
  const on = acBox.children[acAt];
  if (on) on.scrollIntoView({ block: "nearest" });
}

function acToken(input) {
  return (input.value.slice(0, input.selectionStart).match(/[A-Za-z_][A-Za-z0-9_]*$/) || [""])[0];
}

function acOpen(input, all = false) {
  acTarget = input;
  const t = acToken(input).toLowerCase();
  if (!t && !all) { acClose(); return; }
  const names = formulaNames();
  acItems = all ? names : names.filter(n => n.name.toLowerCase().startsWith(t));
  if (!acItems.length) { acClose(); return; }
  acAt = 0;
  const rect = input.getBoundingClientRect();
  acBox.style.top = (rect.bottom + window.scrollY) + "px";
  acBox.style.left = (rect.left + window.scrollX) + "px";
  acBox.style.minWidth = Math.max(rect.width, 250) + "px";
  acPaint();
}

function acAccept(idx) {
  const it = acItems[idx];
  if (!it || !acTarget) { acClose(); return; }
  const input = acTarget;
  const pos = input.selectionStart;
  const t = acToken(input);
  const start = pos - t.length;
  input.value = input.value.slice(0, start) + it.insert + input.value.slice(pos);
  const newPos = start + it.insert.length;
  input.setSelectionRange(newPos, newPos);
  acClose();
  input.dispatchEvent(new Event("input", { bubbles: true }));
  input.focus();
}

form.addEventListener("keydown", e => {
  const el = e.target;
  if (!isFormulaField(el.dataset?.k)) return;
  if (e.ctrlKey && e.code === "Space") {
    e.preventDefault();
    acOpen(el, true);
    return;
  }
  if (!acBox.classList.contains("hide")) {
    if (e.key === "ArrowDown") {
      e.preventDefault();
      acAt = (acAt + 1) % acItems.length;
      acPaint();
    } else if (e.key === "ArrowUp") {
      e.preventDefault();
      acAt = (acAt - 1 + acItems.length) % acItems.length;
      acPaint();
    } else if (e.key === "Enter" || e.key === "Tab") {
      e.preventDefault();
      acAccept(acAt);
    } else if (e.key === "Escape") {
      e.preventDefault();
      acClose();
    }
  }
});

form.addEventListener("input", e => {
  const el = e.target;
  if (isFormulaField(el.dataset?.k)) {
    acOpen(el, false);
  } else {
    acClose();
  }
});

form.addEventListener("blur", e => {
  setTimeout(() => {
    if (document.activeElement !== acTarget) acClose();
  }, 150);
}, true);

const status = (msg, ok) => { const s = document.getElementById("status"); s.textContent = msg; s.className = "status " + (ok ? "ok" : "err"); };
const intakeName = () => "operator_spec.json";
const serveCmd = "python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py --serve";
const runCmd = () => `python3 tools/tisp_registrator/tisp_wrapper_registration_tool.py tools/tisp_registrator/data/output/${opName()}/operator_spec.json`;

document.getElementById("btn-copy").onclick = async () => {
  const text = tabText(tab);
  if (text == null) { status("Nothing to copy yet.", false); return; }
  try { await navigator.clipboard.writeText(text); status("Copied.", true); }
  catch (e) { status("Copy failed: select the text and copy it manually.", false); }
};
function download(text = intakeText(), name = intakeName()) {
  const a = document.createElement("a");
  const type = name.endsWith(".json") ? "application/json" : name.endsWith(".html") ? "text/html" : "text/plain";
  a.href = URL.createObjectURL(new Blob([text], {type}));
  a.download = name; a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}
document.getElementById("btn-download").onclick = () => {
  const text = tabText(tab), name = (TAB_FILES[tab]() || "").split("/").pop();
  if (text == null || !name) { status("Nothing to download yet.", false); return; }
  download(text, name);
  status(tab === "intake" ? `Downloaded ${name}. To generate: ${runCmd()}`
    : `Downloaded ${name}.`, true);
};
document.getElementById("btn-generate").onclick = async () => {
  if (!gen || gen.problems.length) { status("Fix the problems listed under Checks first.", false); return; }
  const opts = {force: document.getElementById("opt-force").checked,
    register: document.getElementById("opt-register").checked};
  status("Generating…", true);
  try {
    const r = await api("/api/write", {intake: buildIntake(), ...opts});
    if (!r.ok) { status(`Not generated: ${r.error}`, false); return; }
    status(["Wrote:", ...r.written, ...(r.notes || []).map(n => `note: ${n}`)].join("\n"), true);
  } catch (e) {
    status(`Not generated: ${e.message}`, false);
  }
};

// ---------- the node's library files (feature third_party_libs): typed, added and removed per device ----------
// A list is state.libgen[key] (a flat array: header_paths) or state.libgen[key][device] (lib_files, host_lib_files)
const libList = (key, device, create) => {
  const holder = device ? (state.libgen[key] ||= {}) : state.libgen;
  const k = device || key;
  if (create && !Array.isArray(holder[k])) holder[k] = typeof holder[k] === "string" && holder[k] ? [holder[k]] : [];
  return holder[k];
};
form.addEventListener("input", e => {
  const el = e.target, row = el.classList.contains("lib-input") ? el.closest("[data-lib-key]") : null;
  if (!row) return;
  const [key, device] = row.dataset.libKey.split(".");
  libList(key, device, true)[+row.dataset.libIdx] = el.value;
  persist(); refresh();
});
form.addEventListener("click", e => {
  const add = e.target.closest(".lib-add"), remove = e.target.closest(".lib-remove");
  if (!add && !remove) return;
  const [key, device] = (add || remove).dataset.libKey.split(".");
  const list = libList(key, device, true);
  if (add) {
    // keep a value typed into the only box, which is not in the state until the next input
    if (!list.length) list.push(add.closest(".lib-group")?.querySelector(".lib-input")?.value ?? "");
    list.push("");
  } else {
    list.splice(+remove.dataset.libIdx, 1);
    if (!list.length) list.push("");
  }
  persist(); render();
});

document.getElementById("btn-example").onclick = () => {
  if (state.info.name && !confirm("Replace the current fields with the example?")) return;
  newGroup = false; state = example(); render();
};
document.getElementById("btn-reset").onclick = () => {
  if (!confirm("Clear all fields?")) return;
  newGroup = false; state = blank(); render();
};
// An imported file goes through the server (form_import), which reads a master JSON into an Operator Spec and
// gives each state's form fields.
async function importFile(f, master) {
  const d = JSON.parse(await f.text());
  if (!d || typeof d !== "object") throw new Error("not a valid JSON object");
  const isMaster = "signal_inputs" in d;
  if (!master && isMaster) {
    throw new Error("This file appears to be a Master JSON, not an Operator Spec. Use 'Import Master JSON…' instead.");
  }
  const r = await api("/api/import", isMaster ? {master: d} : {spec: d});
  if (!r.ok) throw new Error(r.error);
  return {...r, notes: isMaster ? r.notes : master ? ["Imported as master descriptor: code section excluded."] : []};
}
document.getElementById("btn-import-intake").onclick = () => document.getElementById("file-import-intake").click();
document.getElementById("file-import-intake").onchange = async e => {
  const f = e.target.files[0]; e.target.value = "";
  if (!f) return;
  try {
    const r = await importFile(f, false);
    newGroup = false; state = migrate(fromIntake(r.intake, false, r.states)); render();
    status(`Imported operator spec ${f.name}. All fields (including code section) populated.`, true);
  } catch (err) { status(`Could not import operator spec ${f.name}: ${err.message}`, false); }
};

document.getElementById("btn-import-master").onclick = () => document.getElementById("file-import-master").click();
document.getElementById("file-import-master").onchange = async e => {
  const f = e.target.files[0]; e.target.value = "";
  if (!f) return;
  try {
    const r = await importFile(f, true);
    newGroup = false; state = migrate(fromIntake(r.intake, true, r.states)); render();
    status(`Imported master JSON ${f.name}. Fields populated (code section excluded).` +
      (r.notes.length ? "\n" + r.notes.map(n => "• " + n).join("\n") : "") +
      ((r.problems || []).length ? "\nNot valid for this tool:\n" + r.problems.map(n => "• " + n).join("\n") : ""),
      !(r.problems || []).length);
  } catch (err) { status(`Could not import master JSON ${f.name}: ${err.message}`, false); }
};

// The locked library choice and every [data-feature] control
function applyLibraryGating() {
  const lib = document.querySelector('[data-k="info.library"]');
  if (lib) lib.disabled = !feature("library_choice");
  applyFeatures();
}
// The page is served by tisp_wrapper_registration_tool.py: its lists and features (GET /api/info) first, then the fields
async function boot() {
  document.getElementById("opt-register").disabled = true;
  try {
    server = await api("/api/info");
  } catch (e) {
    status(`The generator is not reachable (${e.message}): open this page through ${serveCmd}`, false);
    server = {guiGroups: [], tispRoot: "", tispRootExists: false};
  }
  FEATURES = server.features || null;
  LIBRARY_FEATURES = server.libraryFeatures || {};
  LIBRARY_GROUPS = server.libraryGroups || {};
  STREAM = {...STREAM, ...(server.streamAxes || {})};
  applyVocabulary(server.vocabulary || {});
  applyLibraryGating();
  GUI_GROUPS = server.guiGroups || [];
  FORMULA_FUNCS = server.formulaFunctions || [];
  document.getElementById("gui-group").innerHTML = GUI_GROUPS.map(g => `<option value="${esc(g)}">${esc(g)}</option>`).join("")
    + `<option value="${NEW_GROUP}">+ New group…</option>`;
  document.getElementById("opt-register").checked = true;
  schedulePreview();
  render();
}
boot();
