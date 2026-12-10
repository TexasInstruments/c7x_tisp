# Bitwise AND Const

[Module User Guide](README.md) › [Logic and comparison](logic_and_comparison.md)

## Overview

ANDs every element of an unsigned integer signal with one constant mask. The
mask is tunable at runtime.

![Each bit of the input is ANDed with the matching bit of the constant mask: bits where the mask is 0 are cleared and the others pass through.](diagrams/bitwise-and-const-bits.svg)

```text
out[i] = in0[i] AND constant
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | uint8, uint16, uint32, uint64 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `constant` | — | 0 | Mask ANDed with every element, in the signal's unsigned type (e.g. 0x0F for uint8). |

## Notes

- The mask is an unsigned integer and can be changed at runtime.

---

Previous: [Binary Logic Gate](binary_logic_gate.md) · Next: [Logical Comparator](logical_comparator.md)
