# Gain Offset

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Applies one gain and one offset to every sample of every channel (y = gain * x +
offset).

![A straight line: the gain sets the slope and the offset sets where the line crosses zero input.](diagrams/gain-offset-line.svg)

```text
out[c][n] = gain × in[c][n] + offset
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64, int32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `gainF` | — | 1 | Scalar gain applied to every sample (finite). float for float and double data. |
| `offsetF` | — | 0 | Scalar offset added after the gain (finite). float for float and double data. |
| `gain` | — | 1 | Scalar gain applied to every sample (finite). An integer value for int32 data. |
| `offset` | — | 0 | Scalar offset added after the gain (finite). An integer value for int32 data. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

---

Previous: [Downward Expander](downward_expander.md) · Next: [Gain Smoothing](gain_smoothing.md)
