# Numeric Exception Handler

[Module User Guide](README.md) › [Math and rounding](math_and_rounding.md)

## Overview

Replaces every sample that is not zero or normal (subnormal, NaN, +Inf, -Inf) by
a constant and counts them. float32 or float64; planar layout only.

![Samples that are not zero or normal (subnormal, NaN, positive or negative infinity) are replaced by the constant; all other samples pass through unchanged.](diagrams/numeric-exception.svg)

```text
out[i] = in0[i]        if in0[i] is zero or normal
out[i] = replaceValue  otherwise
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64 | Unrestricted | Planar |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `replaceValue` | — | 0 | Finite value written in place of every subnormal, NaN, +Inf and -Inf sample. |

## Notes

- float32 or float64; planar layout only.
- The number of replaced samples is counted.

---

Previous: [Reciprocal](recip.md) · Next: [Binary Logic Gate](binary_logic_gate.md)
