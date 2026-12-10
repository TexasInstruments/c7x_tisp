# N-Channel Gain Trim Smoothing

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Per-channel trim gain and master gain with a symmetric ramp or one-pole smoothed
fade to each new gain. float32 only, up to 64 channels.

![Applied gain against time after the target gain changes: a symmetric ramp reaches the target after the fade time, while a one-pole smoother approaches it exponentially.](diagrams/gain-nch-trim-smoothing-ramp.svg)

```text
out[c][n] = master[n] × trim[c][n] × in[c][n]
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
| `is_interleaved` | 0, 1 | 1 | Layout mode flag.<br>0 = Planar<br>1 = Interleaved |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `masterGain` | [0, 1000] | 1 | Linear gain applied to every channel on top of its trim gain. |
| `fadeTime` | [0, 10000] | 10 | Ramp duration (symmetric) or time constant (smooth) in ms. 0 applies the target at once. |
| `fadeType` | 0, 1 | 0 | 0 = symmetric ramp (constant dB per sample), 1 = one-pole smoother. |
| `bypassMode` | 0, 1 | 0 | Bypass mode: 0 applies processing, 1 copies input to output.<br>0 = Normal<br>1 = Bypass |
| `pTrimGains[c]` | [0, 1000] | 1 | Per-channel linear trim gain [num_channels]. The target gain of a channel is masterGain * pTrimGains[ch]. |

## Notes

- float32 only, up to 64 channels.

---

Previous: [N-Channel Gain Smoothing](gain_nch_smoothing.md) · Next: [N-Channel Isolate](isolate_nch.md)
