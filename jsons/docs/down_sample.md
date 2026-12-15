# Downsample

[Module User Guide](README.md) › [Filtering and time alignment](filtering_and_time_alignment.md)

## Overview

Keeps every downSampleRatio-th sample along the sample axis, starting at the
chosen phase.

![Every downSampleRatio-th input sample, starting at the phase, is kept; the others are dropped.](diagrams/down-sample.svg)

```text
out[c][m] = in[c][m × downSampleRatio + phase]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `downSampleRatio` | [1, 4294967295] | 1 | Decimation factor (>= 1). Every downSampleRatio-th sample is kept. |
| `phase` | [0, 4294967295] | 0 | Input index of the first kept sample. Must satisfy 0 <= phase < downSampleRatio and phase < numSamples. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

---

Previous: [Upsample](up_sample.md) · Next: [Real FFT 1D Batched](rfft1dBatched.md)
