# FIR Filter

[Module User Guide](README.md) › [Filtering and time alignment](filtering_and_time_alignment.md)

## Overview

Finite impulse response filter. Supports linear-phase and arbitrary measured
responses, and is always stable.

![FIR direct form: delay line, coefficient multipliers and summation](diagrams/fir-taps.svg)

```text
y[n] = Σ h[k] · x[n − k],   k ∈ [0, num_taps − 1]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | Planar |
| `out0` | Output signal | float32 | Same as `in0` | Same as `in0` |

State retained between processing blocks: filter history.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `num_taps` | [1, 512] | 64 | Filter length. Longer filters give finer frequency resolution at higher processing cost and latency. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `bypassMode` | 0, 1 | 0 | 0 = normal processing<br>1 = bypass (input copied to output unprocessed). |
| `coeffs` | — | pass-through | Filter coefficients, float32<br>`[1, num_taps]` = one filter for all channels<br>`[num_channels, num_taps]` = a separate filter per channel. |

---

Previous: [Cascade Biquad](cascade_biquad.md) · Next: [Delay N-Channel](delay_n_channel.md)
