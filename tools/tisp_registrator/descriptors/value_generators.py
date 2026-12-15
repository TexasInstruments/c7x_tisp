"""Value generators: the functions a descriptor's value rules point to (design §4.2).

A value rule (test.signal_chain.ranges.<param>) names one generator defined here and holds its
arguments beside it, e.g. {"generator": "range", "min": 0.5, "max": 2.0}. The generator code holds
no test values: every number comes from the rule or from the parameter's descriptor entry.

Adding a generator is this one function; a descriptor then names it, and nothing else changes
(no list to extend, no schema edit). Every generator has the same form and is called the same
way (params.py):

    @value_generator("<name>", needs=("<rule key>", ...), optional=("<rule key>", ...))
    def <name>(req: Request):
        return <the parameter's whole value: a scalar, or nested lists matching req.shape>

`needs` / `optional` are the rule keys the function reads (req.rule["<key>"]). At start the
generator checks every rule against them: a missing needed key or any other key (a typo) stops
the run naming the descriptor and parameter. The modifiers max and dims are allowed
on every rule (value_rules.MODIFIERS). Operator-specific math lives in operator_value_generators.py
(registered with operator_specific=True; a rule runs one as {"generator": "operator_specific",
"function": "<name>", <its keys>}).

`req` (Request below) holds everything a generator may use: the chain's random generator
(req.rng; use only it, so the suite stays reproducible), the resolved shape, the parameter's
descriptor entry and dtype, the stream dimensions, the rule's arguments, and helpers: req.fill(make) builds the shape
from one sample per element, req.evaluate(expr) evaluates a descriptor expression,
req.cap(lo, hi) applies the rule's `max` and the profile's state scale to an upper bound.

A generator registered with sampled=True draws from a range that the boundary profile overrides with
the descriptor's own min/max (generator `bounds`).
"""

import copy
import math
import zlib
from dataclasses import dataclass
from typing import Any, Callable, Dict, List, NamedTuple, Optional, Tuple

from tisp.common.descriptor_dtype import param_generation_dtype
from .registry import all_distinct, evaluate
from .value_rules import MODIFIERS, rule_problem as check_rule  # noqa: F401 - MODIFIERS re-exported
from ..config import LOG_DECADES, LOG_RATIO, SDK_RANGE_MAX_DISTINCT, SDK_SPAN_PICK


@dataclass
class Request:
    """Everything a generator may use to build one parameter's value."""
    rng: Any                               # random.Random of the chain
    shape: List[int]                       # resolved shape_spec ([] for a scalar)
    prm: dict                              # the parameter's descriptor entry
    dims: Dict[str, Any]                   # stream dimensions and constants resolved so far
    rule: dict                             # the value rule
    limits: dict                           # descriptor min/max (constraints or gui.validate)
    cap: Callable[[Any, Any], Any]         # upper bound after rule.max and the state scale
    spread: float = 1.0                    # 1.0: the full range; smaller pulls it toward the parameter's centre (level backoff, design §4.12)
    sdk_values: Optional[Callable[[], list]] = None   # the parameter's value in every resolved SDK case ([] if none)
    sdk_expr: Optional[str] = None         # the parameter's expression in test.sdk_cases.config, if any
    fast: bool = False                     # partition chains (Profile.fast_values): vectorised design, values need not match the exact path

    @property
    def dtype(self) -> str:
        dtype = self.prm.get("dtype", "float32")
        return param_generation_dtype(self.prm) if isinstance(dtype, dict) else dtype

    def evaluate(self, expr):
        return evaluate(expr, self.dims)

    def fill(self, make: Callable[[], Any]):
        """The shape filled with one make() per element (a scalar for shape [])."""
        def build(shape):
            return make() if not shape else [build(shape[1:]) for _ in range(shape[0])]
        return build(self.shape)


class Generator(NamedTuple):
    fn: Callable[[Request], Any]
    needs: Tuple[str, ...]      # rule keys the generator requires
    optional: Tuple[str, ...]   # rule keys it may read
    sampled: bool               # draws from a range the boundary profile overrides
    operator_specific: bool     # math of one operator (operator_value_generators.py), not general-purpose
    internal: bool = False      # applied by the generator itself; a rule may not name it


GENERATORS: Dict[str, Generator] = {}            # the general generators a rule names in "generator"
OPERATOR_FUNCTIONS: Dict[str, Generator] = {}    # operator-specific math, run by the generator operator_specific


def value_generator(name: str, needs: Tuple[str, ...] = (), optional: Tuple[str, ...] = (),
                    sampled: bool = False, operator_specific: bool = False, internal: bool = False):
    """Register fn(req) -> the parameter's value as the generator `name`, reading the rule
    keys `needs` (required) and `optional`. internal marks a generator the generator applies itself
    (a rule may not name it). operator_specific marks the math of one operator: it is
    registered in OPERATOR_FUNCTIONS, and a rule names it as {"generator": "operator_specific",
    "function": "<name>", ...}."""
    def register(fn: Callable[[Request], Any]) -> Callable[[Request], Any]:
        if name in GENERATORS or name in OPERATOR_FUNCTIONS:
            raise ValueError(f"value generator {name!r} is defined twice")
        (OPERATOR_FUNCTIONS if operator_specific else GENERATORS)[name] = Generator(fn, tuple(needs), tuple(optional), sampled, operator_specific, internal)
        return fn
    return register


def rule_problem(rule: dict) -> Optional[str]:
    """Why a value rule cannot be applied against the registered generators, or None
    (value_rules.rule_problem)."""
    return check_rule(rule, {n: g._asdict() for n, g in GENERATORS.items() if not g.internal},
                      {n: g._asdict() for n, g in OPERATOR_FUNCTIONS.items()},
                      [n for n, g in GENERATORS.items() if g.internal])


def is_int(dtype: str) -> bool:
    return dtype.startswith(("int", "uint"))




def uniform(rng, dtype: str, lo, hi):
    """Uniform in [lo, hi]: an integer for an integer dtype; a range spanning decades, e.g. a gain
    0.01..1000, is drawn per decade, not mostly near its top."""
    if is_int(dtype):
        return rng.randint(int(lo), int(hi))
    if lo > 0 and hi / lo >= LOG_RATIO:
        v = math.exp(rng.uniform(math.log(lo), math.log(hi)))
        return float(f"{v:.6g}")
    return round(rng.uniform(lo, hi), 4)


def narrow(req: Request, lo, hi) -> Tuple[Any, Any]:
    """Narrow [lo, hi] toward the parameter's centre according to req.spread."""
    if req.spread >= 1:
        return lo, hi
    default = req.prm.get("default")
    if isinstance(default, (int, float)) and not isinstance(default, bool) and lo <= default <= hi:
        c = default
    elif lo > 0:
        c = math.sqrt(lo * hi)
    else:
        c = (lo + hi) / 2
    if not is_int(req.dtype) and lo > 0:
        return c * ((lo / c) ** req.spread), c * ((hi / c) ** req.spread)
    lo_p = c + (lo - c) * req.spread
    hi_p = c + (hi - c) * req.spread
    if is_int(req.dtype):
        lo_p, hi_p = int(round(lo_p)), int(round(hi_p))
        if lo_p > hi_p:
            lo_p, hi_p = hi_p, lo_p
    return lo_p, hi_p


def around_default(req: Request, lo, hi) -> Tuple[Any, Any]:
    """A float range spanning decades (hi/lo >= LOG_RATIO, e.g. a gain 0.001..1000) cut to
    LOG_DECADES decades either side of the parameter's default (else of its geometric centre):
    several such values in series would otherwise drive a chain deep into saturation, which
    tells nothing a unit test does not (the bounds profile too: its extremes are sizes)."""
    if is_int(req.dtype) or not (lo > 0 and hi / lo >= LOG_RATIO):
        return lo, hi
    default = req.prm.get("default")
    c = default if (isinstance(default, (int, float)) and not isinstance(default, bool)
                    and lo <= default <= hi and default > 0) else math.sqrt(lo * hi)
    k = 10 ** LOG_DECADES
    return max(lo, c / k), min(hi, c * k)


def descriptor_range(prm: dict, limits: dict) -> bool:
    """True if the descriptor itself gives values to sample: an enum, or both min and max."""
    return "enum" in prm or ("min" in limits and "max" in limits)


# ── sampled: one draw per element ───────────────────────────────────────────

def _filter_where(req: Request, candidates: list, where: str) -> list:
    """Filter candidate values by predicate `where` (binding parameter name and `value`)."""
    pname = req.prm.get("parameter_name")
    kept = [v for v in candidates
            if evaluate(where, {**req.dims, **({pname: v} if pname else {}), "value": v})]
    if not kept:
        raise ValueError(f"{pname}: no value satisfies where={where!r}")
    return kept


def _sample_range(req: Request, lo, hi, step=None, use_around_default: bool = False,
                  where: Optional[str] = None):
    """Shared numeric range sampler: cap -> around_default (optional) -> narrow -> where -> sample."""
    hi = req.cap(lo, hi)
    if use_around_default:
        lo, hi = around_default(req, lo, hi)
    lo, hi = narrow(req, lo, hi)
    if where:
        if step:
            count = int((hi - lo) // step)
            candidates = [_snap(req, lo + step * k) for k in range(count + 1)]
        else:
            candidates = list(range(int(lo), int(hi) + 1))
        pool = _filter_where(req, candidates, where)
        return req.fill(lambda: req.rng.choice(pool))
    if step:
        count = int((hi - lo) // step)
        return req.fill(lambda: _snap(req, lo + step * req.rng.randint(0, count)))
    return req.fill(lambda: uniform(req.rng, req.dtype, lo, hi))


@value_generator("range", needs=("min", "max"), optional=("step", "where"), sampled=True)
def range_(req: Request):
    """Uniform in [rule.min, rule.max] (numbers or expressions of other parameters and dims);
    optional rule.step and rule.where predicate. rule.max also caps the boundary profile."""
    lo, hi = req.evaluate(req.rule["min"]), req.evaluate(req.rule["max"])
    return _sample_range(req, lo, hi, step=req.rule.get("step"), where=req.rule.get("where"))


def _snap(req: Request, value):
    """An integer for an integer parameter, else the value as is."""
    return int(value) if is_int(req.dtype) else value


@value_generator("choices", needs=("choices",), optional=("where",), sampled=True)
def choices(req: Request):
    """One of rule.choices (a list, or an expression returning a list) per element, filtered by rule.where."""
    raw = req.rule["choices"]
    opts = list(req.evaluate(raw)) if isinstance(raw, str) else list(raw)
    if "where" in req.rule:
        opts = _filter_where(req, opts, req.rule["where"])
    return req.fill(lambda: req.rng.choice(opts))


DESCRIPTOR_GENERATOR = "bounds"       # what a parameter without a rule gets


@value_generator(DESCRIPTOR_GENERATOR, internal=True)
def bounds(req: Request):
    """The descriptor's own values per element: its enum uniformly, else uniform in its
    min/max, else its default (None: left out). What a parameter without a rule gets, and what
    the boundary profile uses instead of a sampled generator; named in a rule only to add `max`."""
    if not descriptor_range(req.prm, req.limits):
        default = req.prm.get("default")
        return default if isinstance(default, list) or default is None else req.fill(lambda: default)
    if "enum" in req.prm:
        keys = sorted(req.prm["enum"], key=lambda k: (len(k), k))
        return req.fill(lambda: (lambda k: k if req.dtype == "string" else int(k))(req.rng.choice(keys)))
    lo, hi = req.evaluate(req.limits["min"]), req.evaluate(req.limits["max"])
    return _sample_range(req, lo, hi, use_around_default=True)


def _shape_of(value) -> list:
    """Nested-list shape of value ([] for a scalar); [-1] for ragged lists."""
    if not isinstance(value, list):
        return []
    inner = [_shape_of(x) for x in value]
    if any(s != inner[0] for s in inner):
        return [-1]
    return [len(value)] + (inner[0] if inner else [])


def _flatten(value) -> list:
    return [y for x in value for y in _flatten(x)] if isinstance(value, list) else [value]


def _within_limits(req: Request, value) -> bool:
    """Every numeric element of value within the descriptor's min/max for this node (no limit: True)."""
    lo, hi = req.limits.get("min"), req.limits.get("max")
    lo = req.evaluate(lo) if lo is not None else None
    hi = req.evaluate(hi) if hi is not None else None
    return all((lo is None or x >= lo) and (hi is None or x <= hi)
               for x in _flatten(value) if isinstance(x, (int, float)) and not isinstance(x, bool))


def _sparse_scalar_range(req: Request, values: list) -> Optional[Tuple[Any, Any]]:
    """(smallest, largest) of the SDK values of a scalar number parameter that takes between 2 and
    SDK_RANGE_MAX_DISTINCT distinct values, else None. Not for a parameter with an enum, choices or a
    bool dtype (its values are the allowed ones), nor for arrays."""
    if (req.shape or "enum" in req.prm or "choices" in req.prm or req.dtype in ("bool", "string")
            or not values or any(isinstance(v, (list, bool)) or not isinstance(v, (int, float)) for v in values)):
        return None
    if not 2 <= len(set(values)) <= SDK_RANGE_MAX_DISTINCT:
        return None
    return min(values), max(values)


@value_generator("sdk_cases", internal=True)
def sdk_cases(req: Request):
    """The parameter's values from the operator's SDK case table (test.sdk_cases), else the
    descriptor's own. What a parameter without a rule gets.
    In order: for a scalar number with few distinct SDK values (config.SDK_RANGE_MAX_DISTINCT), with
    probability 1 - config.SDK_SPAN_PICK a uniform draw between the smallest and largest (capped, narrowed
    by the level spread); else the whole value of one case whose shape matches (keeps structure, e.g. a real
    speaker layout); for a parameter whose SDK values are always
    all-distinct arrays, distinct elements (from the pooled SDK elements if enough, else from the
    descriptor enum); each element from the pooled elements of every case; with no SDK values the
    descriptor's values (generator `bounds`). SDK values outside the descriptor's min/max, evaluated
    for this node (e.g. a router index above num_channels - 1), are left out."""
    values = [v for v in (req.sdk_values() if req.sdk_values else []) if _within_limits(req, v)]
    span = _sparse_scalar_range(req, values)
    if span and req.rng.random() >= SDK_SPAN_PICK:
        lo, hi = span
        return _sample_range(req, lo, hi)
    matching = [v for v in values if _shape_of(v) == list(req.shape)]
    if matching:
        return copy.deepcopy(req.rng.choice(matching))
    if values and len(req.shape) == 1 and all_distinct(values):
        pool = sorted({x for v in values for x in _flatten(v)})
        if len(pool) >= req.shape[0]:
            return sorted(req.rng.sample(pool, req.shape[0]))
        if "enum" in req.prm:
            return GENERATORS["distinct"].fn(req)
    if values:
        pool = [x for v in values for x in _flatten(v)]
        return req.fill(lambda: req.rng.choice(pool))
    return GENERATORS[DESCRIPTOR_GENERATOR].fn(req)


def sdk_config_value(req: Request):
    """The value of req.sdk_expr (an expression of test.sdk_cases.config, e.g.
    "rng.uniform(-10, 10, (numRows, numCols))") evaluated with the chain's own dims, a numpy `rng`
    seeded from the chain's rng state (which it does not advance, so other draws are unchanged) and `np`; the same names the SDK case table's evaluation has, as far
    as the chain has them. Raises NameError when the expression needs a name the chain does not
    have (a table column, a scratch key); the caller then falls back to the pooled SDK values."""
    import numpy as np
    from test.unit.common.sdk_cases import _BUILTINS
    ns = {"__builtins__": _BUILTINS, **req.dims, "np": np, "rng": np.random.default_rng(zlib.crc32(repr(req.rng.getstate()).encode()))}
    value = eval(req.sdk_expr, ns)  # noqa: S307 - descriptor-authored
    value = value.tolist() if hasattr(value, "tolist") else value
    if _shape_of(value) != list(req.shape):
        raise ValueError(f"test.sdk_cases.config expression {req.sdk_expr!r} gives shape {_shape_of(value)}, "
                         f"the parameter's shape is {list(req.shape)}")
    return value


# ── structured: the whole value at once ─────────────────────────────────────

@value_generator("fixed", needs=("value",))
def fixed(req: Request):
    """rule.value, always (a test case may still set the parameter itself)."""
    return req.rule["value"]


@value_generator("partition", needs=("total",), internal=True)
def partition(req: Request):
    """`shape[0]` positive integers summing to rule.total (stars and bars)."""
    c, k = int(req.evaluate(req.rule["total"])), req.shape[0]
    cuts = sorted(req.rng.sample(range(1, c), k - 1))
    return [b - a for a, b in zip([0] + cuts, cuts + [c])]


@value_generator("distinct", internal=True)
def distinct(req: Request):
    """Distinct values from the parameter's enum, sorted."""
    keys = sorted(int(k) for k in req.prm["enum"])
    return sorted(req.rng.sample(keys, req.shape[0]))


@value_generator("operator_specific", needs=("function",))
def operator_specific(req: Request):
    """The operator-specific function rule["function"] (operator_value_generators.py), which reads
    its own keys from the rule."""
    return OPERATOR_FUNCTIONS[req.rule["function"]].fn(req)


from . import operator_value_generators  # noqa: E402,F401 - registers the operator-specific generators
