# Logical Comparator

[Module User Guide](README.md) › [Logic and comparison](logic_and_comparison.md)

## Overview

Compares two same-shape inputs element by element with a relational operator and
outputs 1 where it holds and 0 elsewhere.

![Signal flow of Logical Comparator](diagrams/logical-comparator-flow.svg)

```text
out[i] = 1   if in0[i] <op> in1[i]
out[i] = 0   otherwise
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | First operand | int8, uint8, int16, uint16, int32, uint32, int64, uint64, float32, float64 | Unrestricted | As per `is_interleaved` |
| `in1` | Second operand | int8, uint8, int16, uint16, int32, uint32, int64, uint64, float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | Comparison result (1 or 0) | uint16, uint32, uint64, uint8 (by input type) | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `opType` | 0, 1, 2, 3, 4, 5 | 0 | Relational operator applied as input0 <op> input1: 0 ==, 1 !=, 2 <, 3 <=, 4 >, 5 >= (TunableParams::opType, 0..5).<br>0 = ==<br>1 = !=<br>2 = <<br>3 = <=<br>4 = ><br>5 = >= |

## Notes

- The output is 1 where the comparison holds and 0 elsewhere. The inputs have
  the same shape.

---

Previous: [Bitwise AND Const](bitwise_and_const.md) · Next: [Logical Not](logical_not.md)
