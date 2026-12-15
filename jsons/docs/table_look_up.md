# Table Lookup

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Nearest-entry table lookup with clamping: a float sample is mapped linearly from
[minVal, maxVal] onto the table, an int32 sample is the table index.

![The output is the table entry nearest the input; inputs below minVal use the first entry and inputs above maxVal use the last.](diagrams/table-lookup.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, int32 | Unrestricted | Planar |
| `out0` | Output signal | Set by `output_dtype` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `tableSamples` | [1, 65535] | 16 | Number of entries of the table (at least 1). |
| `minVal` | — | 0 | Float input value mapped to the first table entry. Unused for an int32 input. |
| `maxVal` | — | 1 | Float input value mapped to the last table entry. Unused for an int32 input. |
| `tableLookupSize` | [1, 65535] | 256 | Entries of the device lookup table. On C7524 a table of at most this many entries is read from it. |
| `output_dtype` | float32, int32 | float32 | Element type of the table and of the output: float32 for a float32 input; int32 or float32 for an int32 input.<br>float32 = float32<br>int32 = int32 |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `pTable` | — | 0 | Lookup table of tableSamples entries, in the output type. Set at node construction; the node has no setParams. |

## Notes

- A float sample is mapped linearly from [`minVal`, `maxVal`] onto the table; an
  int32 sample is the table index.

---

Previous: [Sample And Hold](sample_and_hold.md) · Next: [Table Row/Column Selector](table_source_row_col_selector.md)
