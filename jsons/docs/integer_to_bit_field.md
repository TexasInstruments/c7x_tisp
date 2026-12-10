# Integer to Bit Field

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Expands each integer into its numBits least-significant bits, MSB-first or LSB-
first. Output is 0/1 per element.

![An integer is expanded into its numBits least significant bits, as 0 or 1 values, most significant bit first or least significant bit first.](diagrams/integer-bit-field.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | int16, int32, int8, uint8, uint16, uint32, int64, uint64 | Unrestricted | Planar |
| `out0` | Output signal | int8, uint8 (by input type) | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `numBits` | [1, 64] | 1 | Number of Bits. |
| `bitOrder` | 0, 1 | 0 | Order of bits.<br>0 = MSB<br>1 = LSB |

---

Previous: [Table Row/Column Selector](table_source_row_col_selector.md) · Next: [Absolute Value](absolute_value.md)
