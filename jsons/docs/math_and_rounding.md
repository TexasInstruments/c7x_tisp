# Math and rounding

[Module User Guide](README.md) › Math and rounding

Modules that apply an element-wise arithmetic or rounding function.

| Module | Function |
| --- | --- |
| [Absolute Value](absolute_value.md) | Element-wise absolute value. |
| [Ceil](ceil.md) | Rounds every sample up to the nearest integer value (element-wise ceiling). |
| [Floor](floor.md) | Rounds every sample down to the nearest integer value (element-wise floor). |
| [Round](round.md) | Rounds every sample to the nearest integer, halfway cases to even (as std::rint). |
| [Reciprocal](recip.md) | Element-wise reciprocal: 1/x for float, or the Q15 exponent and fraction of 1/x for int16. |
| [Numeric Exception Handler](numeric_exception_handler.md) | Replaces every sample that is not zero or normal (subnormal, NaN, +Inf, -Inf) by a constant and counts them. |
