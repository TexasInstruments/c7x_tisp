# Frame Statistics

[Module User Guide](README.md) › [Analysis and detection](analysis_and_detection.md)

## Overview

One statistic across the channels at every sample time of a planar frame:
[num_channels, num_samples] in, one row of num_samples values out. Statistics:
max, min, maxAbs, minAbs, mean, rms, stdDev, variance, avgEnergy, sum,
sumSquares. Planar layout only; float32 and float64.

![A planar block of channels by samples; the chosen statistic is computed across the channels at each sample time, giving one row of values.](diagrams/frame-statistics.svg)

```text
out[n] = statistic over c of in[c][n]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Planar frame, one row of num_samples per channel. | float32, float64 | Unrestricted | Planar |
| `out0` | One row of num_samples values: the statistic of the channels at each sample time. | Same as `in0` | Same as `in0` | Same as `in0` |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `statisticsType` | [0, 10] | 0 | Statistic computed across the channels at every sample time (0 to 10). Can be changed while the graph runs; the kernel is stateless. |

## Notes

- Planar layout only. Statistics: max, min, maxAbs, minAbs, mean, rms, stdDev,
  variance, avgEnergy, sum, sumSquares.

---

Previous: [Envelope Detector](envelope_detector.md) · Next: [Sub Block Statistics](sub_block_statistics.md)
