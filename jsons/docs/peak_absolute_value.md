# Peak Absolute Value

[Module User Guide](README.md) › [Analysis and detection](analysis_and_detection.md)

## Overview

Maximum absolute value of every input row. Planar gives one peak per channel;
interleaved gives one peak per sample across all channels.

![For a planar block, the largest absolute value of each channel row is output as one peak per channel.](diagrams/peak-absolute-value.svg)

```text
peak = max over the row of |in|
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | int8, int16, int32, int64, float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | One peak per input row, as a single row: planar [1, num_channels] (one per channel); interleaved [num_samples, 1] (one per sample, across all channels). Integer type minimum counts as the type maximum (saturating absolute value). | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. The peak is taken per input row: per channel when planar, per sample when interleaved. |

## Notes

- Planar gives one peak per channel; interleaved gives one peak per sample
  across all channels.

---

Previous: [Sub Block Statistics](sub_block_statistics.md) · Next: [RMS Smoothed](rms_smoothed.md)
