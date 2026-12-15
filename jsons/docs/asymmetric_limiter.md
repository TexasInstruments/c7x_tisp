# Asymmetric Limiter

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Limits every sample to [lower, upper]. Samples below lower become lower, samples
above upper become upper, others pass unchanged. The bounds need not be
symmetric about zero and are evaluated at single precision, also for float64
data.

![Output follows the input between the lower and upper bounds, is held at lower below it and at upper above it. The bounds need not be symmetric.](diagrams/asymmetric-limiter-curve.svg)

```text
out[c][n] = min(max(in[c][n], lower), upper)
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

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `lower` | — | −1 | Lower bound (finite). Samples below it are limited to it. |
| `upper` | — | 1 | Upper bound (finite). Samples above it are limited to it. |

## Notes

- The bounds are evaluated at single precision, also for float64 data.

---

Previous: [AGC](agc.md) · Next: [Downward Expander](downward_expander.md)
