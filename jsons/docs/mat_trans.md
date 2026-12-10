# Matrix Transpose

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Converts a multi-channel buffer between interleaved and planar layout. Sample
values are not changed.

![An interleaved buffer transposed to planar layout](diagrams/mat-trans.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | Interleaved or planar |
| `out0` | Transposed signal | float32 | Same as `in0` | Opposite of `in0` |

## Build Time Configurations

None.

## RunTime Tuning Parameters

None.

---

Previous: [Concat](concat.md) · Next: [Type Convert](type_convert.md)
