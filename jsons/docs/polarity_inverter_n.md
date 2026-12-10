# N-Channel Polarity Inverter

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Inverts the polarity of the selected channels with a one-pole smoothed switch,
so it does not click. float32 only.

![The gain applied to a channel moves smoothly from +1 to −1 after the invert flag is set, so the polarity change does not click.](diagrams/polarity-switch.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate in Hz, used to convert smoothingTime (ms) into samples. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `smoothingTime` | [0, 10000] | 10 | Time constant of the polarity switch in ms (one-pole smoother). 0 switches at once. |
| `bypassMode` | 0, 1 | 0 | Bypass mode: 0 applies the polarity, 1 copies input to output.<br>0 = Normal<br>1 = Bypass |
| `pIsInverted[c]` | 0, 1 | 0 | Per-channel invert flag [num_channels] (uint32). 1 = invert the channel, 0 = pass it unchanged. |

## Notes

- float32 only.
- `smoothingTime` = 0 switches the polarity at once.

---

Previous: [N-Channel Isolate](isolate_nch.md) · Next: [Panning](panning.md)
