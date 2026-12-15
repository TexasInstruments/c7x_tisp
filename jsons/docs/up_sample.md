# Upsample

[Module User Guide](README.md) › [Filtering and time alignment](filtering_and_time_alignment.md)

## Overview

Raises the sample count along the sample axis by upSampleRatio, with a
selectable phase offset.

![Each input sample appears at every upSampleRatio-th output position, starting at the phase, so the output is upSampleRatio times longer.](diagrams/up-sample.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `upSampleRatio` | [1, 4294967295] | 1 | Integer upsampling ratio (>= 1). The output is this many times longer along the sample axis. |
| `phase` | [0, 4294967295] | 0 | Output index of the first kept sample. Must satisfy 0 <= phase < upSampleRatio. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## Notes

- The output is `upSampleRatio` times longer along the sample axis.

---

Previous: [Delay N-Channel (DRU, DDR-resident)](delay_dru.md) · Next: [Downsample](down_sample.md)
