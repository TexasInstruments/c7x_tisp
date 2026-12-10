# N-Channel Mute

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Mutes and unmutes individual channels. The transition is ramped over a
configurable fade time, avoiding the click caused by an instantaneous gain
change.

![Channel gain against time for the LINEAR, SMOOTH and HARD fade types](diagrams/mute-fade-curves.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | float32 | Same as `in0` | Same as `in0` |

State retained between processing blocks: fade progress.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `sampling_rate` | [8000, 192000] Hz | 48000 | Sample rate of the chain, used to convert `fade_time` to samples. |
| `is_interleaved` | 0, 1 | 1 | Buffer layout<br>0 = planar<br>1 = interleaved.<br>See [Supported buffer layout types](module_concepts.md#supported-buffer-layout-types). |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `bypassMode` | 0, 1 | 0 | 0 = normal processing<br>1 = bypass (input copied to output unprocessed). |
| `mute_flags[c]` | 0, 1 | 0 | Per channel<br>0 = unmute (fade in)<br>1 = mute (fade out). |
| `fade_type` | 0, 1, 2 | 0 | 0 = LINEAR (constant rate)<br>1 = SMOOTH (exponential)<br>2 = HARD (instantaneous; `fade_time` is ignored). |
| `fade_time` | [0, 1000] ms | 10 | LINEAR: duration of the fade<br>SMOOTH: time constant of the exponential<br>0 = instantaneous. |

## Notes

- `sampling_rate` must match the actual sample rate; otherwise every fade
  duration is scaled by the error.

---

Previous: [N-Channel Gain Trim](gain_nch_trim.md) · Next: [Limiter](limiter.md)
