# Sub Block Statistics

[Module User Guide](README.md) › [Analysis and detection](analysis_and_detection.md)

## Overview

Statistics of the sub-blocks of a planar multichannel block, per channel or over
all channels, or one running statistic over every block since start (stream
mode). Statistics: max, min, maxAbs, mean, rms, stdDev, variance, avgEnergy,
sum, sumSquares. Planar layout only; float32 and float64.

![A channel is split into sub-blocks of subBlockSize samples and one statistic is output for each sub-block.](diagrams/sub-block-statistics.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Planar block, one row of num_samples per channel. subBlockSize must divide num_samples (equal it in stream mode). | float32, float64 | Unrestricted | Planar |
| `out0` | Per channel (flagPerChanStats = 1): num_channels rows; all channels: 1 row. Each row has num_samples / subBlockSize values, or 1 value in stream mode. | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `subBlockSize` | [1, 1000000] | 64 | Samples per sub-block per channel. Must divide the block width (num_samples), and equal it when Stream Mode is On. |
| `flagPerChanStats` | 0, 1 | 1 | 0 = one statistic over all channels (1 output row), 1 = one statistic per channel (num_channels output rows). In stream mode only 0, or a single channel, is allowed. |
| `statisticsType` | [0, 9] | 0 | Statistic computed per sub-block (0 to 9). |
| `streamMode` | 0, 1 | 0 | 0 = one statistic per sub-block of each block, no state. 1 = one running statistic over every block since start (requires Sub-Block Size = num_samples); the output is 1 value. |

## Notes

- Planar layout only. Statistics: max, min, maxAbs, mean, rms, stdDev, variance,
  avgEnergy, sum, sumSquares.

---

Previous: [Frame Statistics](frame_statistics.md) · Next: [Peak Absolute Value](peak_absolute_value.md)
