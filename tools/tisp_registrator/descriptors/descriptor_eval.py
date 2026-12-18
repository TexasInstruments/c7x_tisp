# descriptors/descriptor_eval.py
"""Pure descriptor formula and memory policy evaluator.

Given an operator descriptor + an evaluation context (shape dims, dtype_size,
alignment, vec_size_bytes, scalar constants), compute buffer sizes, pitches, and
scratch sizes. NO planner mutation, NO TVM dependency — unit-testable in
isolation. Shared across memory planner, codegen, and evaluation modules.
"""

import ast
from dataclasses import dataclass
from typing import Callable, Optional


def align_up(n: int, a: int) -> int:
    """Align value n upwards to multiple of a."""
    return ((n + a - 1) // a) * a


def pow2_ceil(n: int) -> int:
    """Smallest power of two >= n (1 for n <= 1)."""
    return 1 << max(int(n) - 1, 0).bit_length()


@dataclass(frozen=True)
class FormulaFunc:
    """A function the descriptor formulas may call: its implementation, argument count and usage line."""
    impl: Callable
    min_args: int
    max_args: Optional[int]     # None: any number
    usage: str


# The one list of formula functions. Everything that reads a formula follows it: eval_formula, the
# signal chain generator, the custom operator tool's checks and formula editor, and the kernel
# generator's C++ forms (tisp_kernel_generator.C_FORMS, which a test keeps complete). A new function
# is one entry here, plus its C++ form when the node's own size check is to cover it.
FORMULA_FUNCS = {
    "max": FormulaFunc(max, 1, None, "max(a, b, ...): the largest value (or of one list)"),
    "min": FormulaFunc(min, 1, None, "min(a, b, ...): the smallest value (or of one list)"),
    "sum": FormulaFunc(sum, 1, 1, "sum(list): the total of a per-stream list"),
    "align_up": FormulaFunc(align_up, 2, 2, "align_up(n, a): n rounded up to a multiple of a"),
    "pow2_ceil": FormulaFunc(pow2_ceil, 1, 1, "pow2_ceil(n): the smallest power of two >= n"),
}


def formula_namespace(**extra) -> dict:
    """Globals for eval() of a formula: the formula functions (plus extra) and nothing else."""
    return {"__builtins__": {**{name: f.impl for name, f in FORMULA_FUNCS.items()}, **extra}}


_FORMULA_GLOBALS = formula_namespace()


def eval_formula(formula: str, ctx: dict) -> int:
    """Safely evaluate a memory formula with context."""
    return int(eval(formula, _FORMULA_GLOBALS, ctx))


def resolve_ele_count(dtype_size: int, vec_size_bytes: int, float_dual_fetch: bool = True) -> int:
    """Elements per vector fetch -- 2x for float32/float64 when dual fetch is active."""
    if float_dual_fetch and dtype_size in (4, 8):
        return 2 * (vec_size_bytes // dtype_size)
    return vec_size_bytes // dtype_size


def resolve_buffer_policy(policy: dict, eval_ctx: dict):
    """
    Compute (size_bytes, pitch_bytes) for one input, output or scratch buffer.

    A buffer is its size_formula and, when the constructor takes a row stride,
    its pitch_formula; pitch is None without one. Padding is written into the
    formula: vec_ele_count (the elements of one vector fetch) and alignment
    are in the context, so a vector-padded buffer is
    "align_up(dim0, vec_ele_count) * dim1 * dtype_size" and a layout-dependent
    one is a conditional expression.
    """
    if policy is None:
        return 0, None
    size  = eval_formula(policy["size_formula"], eval_ctx) if "size_formula" in policy else 0
    pitch = (eval_formula(policy["pitch_formula"], eval_ctx)
             if "pitch_formula" in policy else None)
    return size, pitch


def _product_factors(node):
    """The factors of a top-level product, left to right ("a * (b + c) * d" -> a, b + c, d)."""
    if isinstance(node, ast.BinOp) and isinstance(node.op, ast.Mult):
        return _product_factors(node.left) + [node.right]
    return [node]


def _shape_of(node):
    """(width, height) ast nodes of a state size written rows * row_length * dtype_size, or None.
    A conditional size has the conditional shape of its branches."""
    if isinstance(node, ast.IfExp):
        body, orelse = _shape_of(node.body), _shape_of(node.orelse)
        if body is None or orelse is None:
            return None
        return tuple(ast.IfExp(test=node.test, body=b, orelse=o) for b, o in zip(body, orelse))
    factors = _product_factors(node)
    if len(factors) < 2 or not (isinstance(factors[-1], ast.Name) and factors[-1].id == "dtype_size"):
        return None
    rows = factors[:-2]
    height = rows[0] if rows else ast.Constant(1)
    for f in rows[1:]:
        height = ast.BinOp(left=height, op=ast.Mult(), right=f)
    return factors[-2], height


def state_shape(size_formula: str):
    """
    (width, height) formulas of a state buffer, read off its size_formula.

    A state's size is written rows * row_length * dtype_size: the factor before
    the trailing dtype_size is the row length (TISP_BufDesc2D width), the
    factors before it the rows (height, 1 when there are none), so
    "dim0 * (dim1 + filterSize - 1) * dtype_size" is dim0 rows of
    dim1 + filterSize - 1 elements. A conditional size has the conditional shape
    of its branches. A size in any other form (padded, e.g.
    "align_up(dim1 * dtype_size, 64)") is one row of size / dtype_size elements.
    """
    tree = ast.parse(size_formula, mode="eval").body
    shape = _shape_of(tree)
    if shape is None:
        return f"({size_formula}) // dtype_size", "1"
    return tuple(ast.unparse(ast.fix_missing_locations(n)) for n in shape)


def shape_spec_axes(shape_spec: str) -> list:
    """The axes of a shape_spec string, e.g. '[n, sum(num_channels), num_channels[0]]'.

    Only the outer bracket pair is removed and only top-level commas split, so an
    axis may itself index or call (num_channels[0], max(a, b)).
    """
    text = str(shape_spec).strip()
    if text.startswith("[") and text.endswith("]"):
        text = text[1:-1]
    axes, depth, start = [], 0, 0
    for k, ch in enumerate(text):
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth -= 1
        elif ch == "," and depth == 0:
            axes.append(text[start:k])
            start = k + 1
    axes.append(text[start:])
    return [a.strip() for a in axes if a.strip()]
