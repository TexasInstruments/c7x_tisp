# Non-Zero Check

[Module User Guide](README.md) › [Logic and comparison](logic_and_comparison.md)

## Overview

Logical ALL / ANY non-zero reduction of the two-dimensional input to one row of
flags. Output element j is 1 if all (opType 0) or any (opType 1) of the input
elements it covers are non-zero, else 0, in the input's data type. axisType 0
(ROW) reduces down the rows, giving one flag per column (output width = input
width); axisType 1 (COLUMN) reduces across each row, giving one flag per row
(output width = input height). In interleaved layout the input is [num_samples,
num_channels], in planar layout [num_channels, num_samples]; the output is
always a single row.

![The two-dimensional input is reduced down its rows to one row of flags: each flag is 1 if all (or any) of the elements it covers are non-zero.](diagrams/non-zero-check.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input matrix. Interleaved [num_samples, num_channels], planar [num_channels, num_samples]. An element equal to zero (including -0.0) counts as zero; NaN counts as non-zero. | int8, uint8, int16, uint16, int32, uint32, int64, uint64, float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | One row of 0/1 flags in the input's data type. axisType 0 (ROW, one flag per input column): width of the input (interleaved num_channels, planar num_samples); axisType 1 (COLUMN, one flag per input row): height of the input (interleaved num_samples, planar num_channels). | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `opType` | 0, 1 | 0 | Reduction: 0 = ALL (flag is 1 if all covered elements are non-zero), 1 = ANY (flag is 1 if any covered element is non-zero). |
| `axisType` | 0, 1 | 0 | Axis: 0 = ROW reduces down the rows (one flag per column position, output width = input width), 1 = COLUMN reduces across each row (one flag per row, output width = input height). |
| `is_interleaved` | 0, 1 | 1 | 0 = planar: input [num_channels, num_samples], output [1, W]; 1 = interleaved: input [num_samples, num_channels], output [1, W] (the node's isInterleave flag; the output is a single row either way). |

## Notes

- In interleaved layout the input is [num_samples, num_channels]; in planar
  layout [num_channels, num_samples]. The output is always a single row.

---

Previous: [Logical Not](logical_not.md) · Next: [Threshold Detector](threshold_detector.md)
