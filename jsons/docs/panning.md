# Panning

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

2D Vector Base Amplitude Panning (VBAP): positions a mono input across a
horizontal speaker layout with first-order exponential gain smoothing.

![Signal flow of Panning](diagrams/panning-flow.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Mono input: [num_samples, 1] interleaved, [1, num_samples] planar. | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | One channel per speaker: [num_samples, num_out_channels] interleaved, [num_out_channels, num_samples] planar. | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate in Hz, used to derive the smoothing coefficient; must be greater than zero. |
| `num_out_channels` | [2, 16] | 2 | Number of output channels. Must equal config.shape[0]. |
| `is_interleaved` | 0, 1 | 1 | Layout mode flag: 0 = planar (mono [1, num_samples] -> [num_out_channels, num_samples]), 1 = interleaved (mono [num_samples, 1] -> [num_samples, num_out_channels]). |
| `pChannelConfig` | [0, 20] | [0, 4] | Speaker type (AUDIOLIB_CHANNEL_TYPE) of each output channel [num_out_channels]. At least two distinct directions are required; the LFE gets zero gain. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `sourceAzimuth` | [−180, 180] | 0 | Source direction: 0 = front centre, negative = left. |
| `smoothingTime` | [0, 10000] | 0 | Gain smoothing time constant in ms; finite and >= 0, 0 applies the target gains at once. |

---

Previous: [N-Channel Polarity Inverter](polarity_inverter_n.md) · Next: [Effect Blend](effect_blend.md)
