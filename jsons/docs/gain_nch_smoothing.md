# N-Channel Gain Smoothing

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Per-channel linear gain that fades to a new gain with a symmetric (constant dB
per sample) ramp or a one-pole smoother, continued across frames.

![Applied gain against time after the target gain changes: a symmetric ramp reaches the target after the fade time, while a one-pole smoother approaches it exponentially.](diagrams/gain-nch-smoothing-ramp.svg)

```text
out[c][n] = g[c][n] × in[c][n]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate in Hz, used to convert fadeTime to samples. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `fadeTime` | [0, 10000] | 10 | Ramp duration (symmetric) or time constant (smooth) in ms. 0 applies the target at once. |
| `fadeType` | 0, 1 | 0 | 0 = symmetric ramp (constant dB per sample), 1 = one-pole smoother. |
| `bypassMode` | 0, 1 | 0 | Bypass mode: 0 applies processing, 1 copies input to output.<br>0 = Normal<br>1 = Bypass |
| `pGains[c]` | [−1000, 1000] | 1 | Target linear gain per channel [num_channels]. The symmetric fade needs gains >= 0. |

---

Previous: [Gain Smoothing](gain_smoothing.md) · Next: [N-Channel Gain Trim Smoothing](gain_nch_trim_smoothing.md)
