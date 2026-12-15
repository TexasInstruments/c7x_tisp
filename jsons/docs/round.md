# Round

[Module User Guide](README.md) › [Math and rounding](math_and_rounding.md)

## Overview

Rounds every sample to the nearest integer, halfway cases to even (as
std::rint).

![Staircase output: each input moves to the nearest integer, with halfway cases going to the even integer.](diagrams/round-curve.svg)

```text
out[c][n] = rint(in[c][n])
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

## Notes

- Halfway cases round to even, as `std::rint`.

---

Previous: [Floor](floor.md) · Next: [Reciprocal](recip.md)
