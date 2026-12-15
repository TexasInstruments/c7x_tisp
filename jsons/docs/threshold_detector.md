# Threshold Detector

[Module User Guide](README.md) › [Logic and comparison](logic_and_comparison.md)

## Overview

Compares every input element with a scalar threshold (== != < <= > >=) and
outputs 1 where it holds, 0 elsewhere, as the unsigned integer type of the
input's size. Threshold and operator are runtime-tunable.

![Output steps from 0 to 1 where the input crosses the threshold; shown for the greater-than operator.](diagrams/threshold-step.svg)

```text
out[i] = 1   if in0[i] <op> threshold
out[i] = 0   otherwise
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64, int8, uint8, int16, uint16, int32, uint32, int64, uint64 | Unrestricted | As per `is_interleaved` |
| `out0` | 1 where the comparison holds, else 0; unsigned integer of the input's size. | uint16, uint32, uint64, uint8 (by input type) | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `threshold` | — | 0 | Scalar every input element is compared with. Held as float32 by TVM and cast to the node's element type. |
| `opType` | 0, 1, 2, 3, 4, 5 | 0 | Relational operator: output is 1 where input <op> threshold holds, else 0.<br>0 = ==<br>1 = !=<br>2 = <<br>3 = <=<br>4 = ><br>5 = >= |

---

Previous: [Non-Zero Check](non_zero_check.md) · Next: [Clipping Detector](clipping_detector.md)
