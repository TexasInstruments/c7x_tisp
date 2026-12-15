# Logical Not

[Module User Guide](README.md) › [Logic and comparison](logic_and_comparison.md)

## Overview

Element-wise logical NOT: 1 where the input is zero, otherwise 0, in the input's
data type.

![Output is 1 only where the input is zero and 0 for every non-zero input.](diagrams/logical-not.svg)

```text
out[i] = 1   if in0[i] == 0
out[i] = 0   otherwise
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | int8, uint8, int16, uint16, int32, uint32, int64, uint64, float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## Notes

- The output has the data type of the input.

---

Previous: [Logical Comparator](logical_comparator.md) · Next: [Non-Zero Check](non_zero_check.md)
