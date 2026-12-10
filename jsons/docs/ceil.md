# Ceil

[Module User Guide](README.md) › [Math and rounding](math_and_rounding.md)

## Overview

Rounds every sample up to the nearest integer value (element-wise ceiling).

![Staircase output: each input is raised to the next integer at or above it.](diagrams/ceil-curve.svg)

```text
out[c][n] = ceil(in[c][n])
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

---

Previous: [Absolute Value](absolute_value.md) · Next: [Floor](floor.md)
