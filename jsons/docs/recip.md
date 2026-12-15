# Reciprocal

[Module User Guide](README.md) › [Math and rounding](math_and_rounding.md)

## Overview

Element-wise reciprocal: 1/x for float, or the Q15 exponent and fraction of 1/x
for int16.

![Output is the reciprocal of the input: a hyperbola that grows without bound as the input approaches zero from either side.](diagrams/recip-curve.svg)

```text
out[i] = 1 / in0[i]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | int16, float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | float32/float64: 1/x, same shape as the input. int16: an exponent and a fraction per element, so every row has twice the input's width. | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `storeStyle` | 0, 1, 2 | 0 | Output layout. float32/float64: 0 (LINEAR). int16: 1 (HSTACK: exponents then fractions) or 2 (INTERLEAVE: exponent, fraction pairs).<br>0 = LINEAR<br>1 = HSTACK<br>2 = INTERLEAVE |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## Notes

- For int16 input the output holds a Q15 exponent and fraction per element, so
  each row is twice as wide as the input.

---

Previous: [Round](round.md) · Next: [Numeric Exception Handler](numeric_exception_handler.md)
