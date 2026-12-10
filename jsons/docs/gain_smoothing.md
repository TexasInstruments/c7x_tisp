# Gain Smoothing

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Applies one gain to every channel, ramping from the running gain to targetGain
over fadeTime ms.

![Applied gain against time after the target gain changes: a symmetric ramp reaches the target after the fade time, while a one-pole smoother approaches it exponentially.](diagrams/gain-smoothing-ramp.svg)

```text
out[c][n] = g[n] × in[c][n]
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
| `gainUnit` | 0, 1 | 0 | Unit of targetGain: 0 linear, 1 dB. Fixed at construction.<br>0 = Linear<br>1 = dB |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `targetGain` | [−120, 1000] | 1 | Gain the ramp moves to, in gainUnit: linear [0, 1000] or dB [-120, 60]; must be > 0 for the symmetric fade. |
| `fadeTime` | [0, 10000] | 10 | Ramp duration (symmetric) or time constant (smooth). 0 applies the target at once. |
| `fadeType` | 0, 1 | 0 | 0 = symmetric ramp (constant dB per sample), 1 = one-pole smoother. |
| `bypassMode` | 0, 1 | 0 | Bypass mode: 0 applies processing, 1 copies input to output.<br>0 = Normal<br>1 = Bypass |

## Notes

- The gain ramps from its running value to `targetGain` over `fadeTime` ms; the
  same gain applies to every channel.

---

Previous: [Gain Offset](gain_offset.md) · Next: [N-Channel Gain Smoothing](gain_nch_smoothing.md)
