# N-Channel Isolate

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Plays only the isolated channels: while any channel is isolated, every other
channel fades to silence; with none isolated all channels play. float32 only.

![Gain of a channel that is not isolated falls to silence over the fade time once another channel is isolated; the isolated channel keeps its level.](diagrams/isolate-fade.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `samplingRate` | [8000, 192000] | 48000 | Sampling rate in Hz. Used to convert fade_time (ms) into samples. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `fadeTime` | [0, 1000] | 10 | Fade duration in milliseconds. 0 = instant switch. Applied on every set. |
| `fadeType` | 0, 1, 2, 3 | 0 | Fade curve shape. 0 = LINEAR (constant-rate ramp), 1 = SMOOTH (first-order exponential), 2 = HARD (instantaneous, ignores fade_time), 3 = SYMMETRIC (linear in dB). |
| `bypassMode` | 0, 1 | 0 | Bypass mode: 0 applies processing, 1 copies input to output.<br>0 = Normal<br>1 = Bypass |
| `pIsIsolated[c]` | 0, 1 | 0 | Per-channel isolate flag [num_channels] (uint32). 1 = isolate (play), 0 = not isolated (muted while any channel is isolated; all channels play when none is isolated). Each element must be 0 or 1. |

## Notes

- float32 only.
- `fadeTime` = 0 switches instantly.

---

Previous: [N-Channel Gain Trim Smoothing](gain_nch_trim_smoothing.md) · Next: [N-Channel Polarity Inverter](polarity_inverter_n.md)
