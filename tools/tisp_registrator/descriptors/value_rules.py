"""Checks of a value rule (test.signal_chain.ranges.<param>) that need no TVM and no generator code.

They run on tables of generator metadata ({name: {needs, optional, sampled}}, and the operator-specific functions {name: {needs, optional}}), so the signal chain
generator (its registry, value_generators.GENERATORS) and the custom operator tool (which reads the decorators
with ast) apply the same rules without a list of their own.
"""

import json
import re
from typing import Any, Collection, Dict, List, Mapping, Optional

# Modifiers every rule may carry, whatever its generator (params.py applies them).
MODIFIERS = ("generator", "max", "dims")
CARRIER = "sdk_cases"   # internal (what a parameter without a rule gets), but a rule may name it to carry `dims` and `max` alone
OPERATOR_SPECIFIC = "operator_specific"   # the generator that runs the operator-specific function rule["function"]


def allowed_modifiers(sampled: bool) -> List[str]:
    """The modifiers a generator's rule may carry besides `generator`."""
    return [m for m in MODIFIERS if m != "generator"]


def dims_form_problem(dims: Any) -> Optional[str]:
    """Why a rule's `dims` is not {"<axis>": {"choices": [<option>, ...]}}, or None."""
    if not isinstance(dims, dict):
        return 'dims must be {"<axis>": {"choices": [...]}}'
    for axis, spec in dims.items():
        if isinstance(spec, list):
            return f'dims.{axis}: write {{"choices": {json.dumps(spec)}}} instead of the bare list'
        if not (isinstance(spec, dict) and set(spec) == {"choices"} and isinstance(spec["choices"], list)
                and spec["choices"]):
            return f'dims.{axis} must be {{"choices": [<option>, ...]}} with at least one option'
    return None


def rule_problem(rule: dict, generators: Mapping[str, Mapping[str, Any]],
                 functions: Optional[Mapping[str, Mapping[str, Any]]] = None,
                 internal: Collection[str] = ()) -> Optional[str]:
    """Why a value rule cannot be applied, or None: unknown generator, a needed key missing, a
    key the generator does not read; an internal generator (applied by the generator itself) may not be named.
    `generators` maps a name to its needs / optional / sampled; `functions` maps an
    operator-specific function to its needs / optional, for the generator `operator_specific`
    ({"generator": "operator_specific", "function": "<name>", <the function's keys>})."""
    functions = functions or {}
    name = rule.get("generator")
    if name == CARRIER:
        unknown = sorted(set(rule) - {"generator", "dims", "max"})
        if unknown:
            return f"generator {name!r} only carries dims and max; it does not read {', '.join(unknown)}"
        return dims_form_problem(rule["dims"]) if "dims" in rule else None
    if name in internal:
        return f"generator {name!r} is applied automatically; remove this rule"
    if name in functions and name not in generators:
        return (f"{name!r} is an operator-specific function: write "
                f'{{"generator": "{OPERATOR_SPECIFIC}", "function": "{name}", ...}}')
    gen = generators.get(name)
    if gen is None:
        return f"unknown generator {name!r} (known: {', '.join(sorted(generators))})"
    needs, optional = list(gen["needs"]), list(gen["optional"])
    label = f"generator {name!r}"
    missing = [k for k in needs if k not in rule]
    if missing:
        return f"{label} needs {', '.join(missing)}"
    if name == OPERATOR_SPECIFIC:
        fname = rule["function"]
        fn = functions.get(fname)
        if fn is None:
            return f"unknown function {fname!r} (available: {', '.join(sorted(functions))})"
        needs += fn["needs"]
        optional += fn["optional"]
        label = f"function {fname!r}"
        missing = [k for k in fn["needs"] if k not in rule]
        if missing:
            return f"{label} needs {', '.join(missing)}"
    if "dims" in rule:
        problem = dims_form_problem(rule["dims"])
        if problem:
            return problem
    known = set(MODIFIERS) | set(needs) | set(optional)
    unknown = sorted(set(rule) - known)
    if unknown:
        return f"{label} does not read {', '.join(unknown)} (reads: {', '.join(sorted(known))})"
    return None


def dims_needed(prm: dict, derived: Mapping[str, str]) -> List[str]:
    """The axes of the parameter's shape_spec that are defined from the parameter's own size
    (`derived`, the descriptor's shape_helpers.computed, e.g. "max(1, pCoeffs_size // filterSize)"). Nothing else in the chain fixes
    their value, so the parameter's value rule needs a `dims` entry for each."""
    own = re.compile(rf"\b{re.escape(str(prm.get('parameter_name')))}_size\b")
    used = re.findall(r"[A-Za-z_]\w*", str(prm.get("shape_spec", "")))
    return [axis for axis in dict.fromkeys(used) if axis in derived and own.search(str(derived[axis]))]


def dims_problem(prm: dict, rule: Mapping[str, Any], where: str, derived: Mapping[str, str]) -> Optional[str]:
    """Why the rule lacks the dims the parameter's shape needs, or None."""
    missing = [a for a in dims_needed(prm, derived) if a not in (rule.get("dims") or {})]
    if not missing:
        return None
    return (f"{where}: shape needs {', '.join(missing)} (defined from {prm['parameter_name']}'s own size); "
            f"add a dims rule")


STREAM_DIMS = ("num_channels", "num_samples")   # the dimensions every chain draws for its stream


def varying_dims(prm: dict, scalar_rules: Mapping[str, Mapping[str, Any]],
                 derived: Mapping[str, str] = {}) -> List[str]:
    """The names in the parameter's shape_spec whose value differs from chain to chain: the stream
    dimensions, and the scalar parameters (name -> value rule) not pinned by a `fixed` rule (numStages
    is drawn per chain). Axes the parameter defines from its own size (dims_needed) are not listed."""
    own = set(dims_needed(prm, derived))
    used = dict.fromkeys(re.findall(r"[A-Za-z_]\w*", str(prm.get("shape_spec", ""))))
    return [n for n in used if n not in own and (n in STREAM_DIMS or (
        n in scalar_rules and scalar_rules[n].get("generator") != "fixed"))]


def _axis_count(shape_spec: str) -> int:
    """Number of axes in a shape_spec such as "[numStages, 5]" (commas inside brackets or parentheses
    belong to one axis)."""
    depth, count = 0, 1
    for ch in str(shape_spec).strip()[1:-1]:
        depth += ch in "([{"
        depth -= ch in ")]}"
        count += ch == "," and depth == 0
    return count


def constrained_varying(prm: dict, rule: Mapping[str, Any], scalar_rules: Mapping[str, Mapping[str, Any]],
                        derived: Mapping[str, str], has_range: bool, has_sdk_rule: bool = False) -> bool:
    """True for an array of 2+ axes whose shape varies per chain, with a descriptor range and no
    rule nor SDK expression: its values come from the range at the chain's own shape (generator
    `bounds`), never from pooled SDK case elements, whose rows are coherent sets."""
    return bool(has_range and not rule and not has_sdk_rule and "shape_spec" in prm
                and _axis_count(prm["shape_spec"]) >= 2 and varying_dims(prm, scalar_rules, derived))


def no_rule_warning(prm: dict, rule: Mapping[str, Any], scalar_rules: Mapping[str, Mapping[str, Any]],
                    where: str, has_sdk_values: bool = True, has_range: bool = True,
                    has_sdk_rule: bool = False, derived: Mapping[str, str] = {}) -> Optional[str]:
    """A warning when an array parameter has no value rule and the SDK case values cannot give it a
    sensible value at a shape that varies per chain. Without a rule, sdk_cases takes a case of the
    right shape, else fills the shape element by element from the pooled case elements (fine for a
    1-D per-channel array), else the descriptor's range per element. It fails when
      (a) the shape is 1-D, there are no SDK values and no descriptor range: the descriptor's
          default, one fixed shape, is all that is left;
      (b) the shape has 2+ axes: its rows are coherent sets (biquad stages) that pooling mixes
          (an error at generator startup, no_rule_error).
    `has_sdk_rule`: test.sdk_cases.config has an expression for the parameter, which the generator
    evaluates with the chain's own dims, so it counts as a rule.
    Only a shape that varies per chain counts. None otherwise. A 2+-axis array with a descriptor
    range (enum or min and max) is filled from it at the chain's own shape: no warning."""
    if rule or has_sdk_rule or "shape_spec" not in prm:
        return None
    varying = varying_dims(prm, scalar_rules, derived)
    if not varying:
        return None
    if _axis_count(prm["shape_spec"]) >= 2:
        if has_range:
            return None
        why = "its rows are coherent sets that the SDK case elements, pooled, would mix"
    elif not has_sdk_values and not has_range:
        why = "it has no SDK case values and no min/max or choices, so only a fixed default shape is left"
    else:
        return None
    return (f"{where}: shape {prm['shape_spec']} depends on per-chain dims ({', '.join(varying)}) and has no "
            f"value rule; {why}. Add a rule")


def no_rule_error(prm: dict, rule: Mapping[str, Any], scalar_rules: Mapping[str, Mapping[str, Any]],
                  op: str, has_sdk_rule: bool = False, derived: Mapping[str, str] = {},
                  has_range: bool = False) -> Optional[str]:
    """The error for an array parameter of 2+ axes whose shape varies per chain and that has neither
    a signal chain rule, an SDK config expression nor a descriptor range (enum, or min and max:
    constrained_varying) (case (b) of no_rule_warning), else None."""
    if rule or has_sdk_rule or has_range or "shape_spec" not in prm or _axis_count(prm["shape_spec"]) < 2:
        return None
    varying = varying_dims(prm, scalar_rules, derived)
    if not varying:
        return None
    name = prm["parameter_name"]
    return (f"{op}: test.signal_chain.ranges.{name} is missing: shape {prm['shape_spec']} depends on per-chain "
            f"dims ({', '.join(varying)}) and its rows are coherent sets that pooled SDK case elements would "
            f"mix. Declare a value rule for {name} (or an expression for it in test.sdk_cases.config)")
