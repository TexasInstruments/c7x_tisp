# Binary Logic Gate

[Module User Guide](README.md) › [Logic and comparison](logic_and_comparison.md)

## Overview

Applies a bitwise operator (AND, OR or XOR, selected by opType) to every pair of
elements of two same-shape unsigned integer inputs (uint8, uint16, uint32 or
uint64) and writes the result. The operator is tunable at runtime.

![Bits of two 8-bit inputs combined with a bitwise AND; the output bit is 1 only where both input bits are 1.](diagrams/binary-logic-bits.svg)

```text
out[i] = in0[i] AND in1[i]    (opType 0)
out[i] = in0[i] OR  in1[i]    (opType 1)
out[i] = in0[i] XOR in1[i]    (opType 2)
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | First operand, same shape and type as input1; unsigned integer elements. | uint8, uint16, uint32, uint64 | Unrestricted | As per `is_interleaved` |
| `in1` | Second operand, same shape and type as input0. | uint8, uint16, uint32, uint64 | Unrestricted | As per `is_interleaved` |
| `out0` | Element-wise bitwise AND / OR / XOR of the two inputs, same type and shape. | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]; both inputs and the output share the layout. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `opType` | 0, 1, 2 | 0 | Bitwise operator applied to every element pair (0 = AND, 1 = OR, 2 = XOR). |

## Notes

- Both inputs must have the same shape and an unsigned integer type.

---

Previous: [Numeric Exception Handler](numeric_exception_handler.md) · Next: [Bitwise AND Const](bitwise_and_const.md)
