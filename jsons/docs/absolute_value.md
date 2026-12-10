# Absolute Value

[Module User Guide](README.md) › [Math and rounding](math_and_rounding.md)

## Overview

Element-wise absolute value.

![Output equals the absolute value of the input: a V shape with its vertex at zero.](diagrams/abs-curve.svg)

```text
out[c][n] = |in[c][n]|
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | int8, int16, int32, int64, float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

---

Previous: [Integer to Bit Field](integer_to_bit_field.md) · Next: [Ceil](ceil.md)
