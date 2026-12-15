# Table Row/Column Selector

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Table row/column selector. For every int32 index in the input, copies the
selected row or column of a numRows x numCols table to the output (the index is
clamped to the table). Row select emits one row of numCols values per index,
column select one column of numRows values per index. Planar layout writes one
output row per index ([num_indices, sel_len]); interleaved layout writes one
output column per index ([sel_len, num_indices]).

![For each integer index, the selected row (or column) of the table is copied to the output; the index is clamped to the table.](diagrams/table-row-col-selector.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | int32 table indices: num_channels rows of num_indices values, rows packed (all elements are taken in memory order). Out-of-range indices are clamped to the table. | int32 | Unrestricted | As per `is_interleaved` |
| `out0` | Selected table rows (planar) or columns (interleaved), one per index. | Set by `output_dtype` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `numRows` | [1, 65535] | 4 | Number of rows of the table (numRows, at least 1). |
| `numCols` | [1, 65535] | 4 | Number of columns of the table (numCols, at least 1). |
| `isColSelect` | 0, 1 | 0 | 0: an index selects a table row (selLen = numCols); 1: an index selects a table column (selLen = numRows).<br>0 = Row select<br>1 = Column select |
| `is_interleaved` | 0, 1 | 1 | 0 = planar: one output row per index, output [num_channels * num_indices, selLen]; 1 = interleaved: one output column per index, output [selLen, num_channels * num_indices] (the node's isInterleave flag; it needs the transpose scratch). |
| `output_dtype` | int32, int64, uint32, uint64, float32, float64 | float32 | Element type of the table and of the output (the node's template type T): int32, int64, uint32, uint64, float32 or float64.<br>int32 = int32<br>int64 = int64<br>uint32 = uint32<br>uint64 = uint64<br>float32 = float32<br>float64 = float64 |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `pTable` | — | 0 | Packed row-major table of numRows x numCols float32 entries; element (row, col) is pTable[row * numCols + col]. Set at node construction (TableSourceRowColSelectorTunableParams::pTable); the node has no setParams, so it is not runtime tunable. Default is an all-zero table. |

## Notes

- Planar layout writes one output row per index; interleaved layout writes one
  output column per index.

---

Previous: [Table Lookup](table_look_up.md) · Next: [Integer to Bit Field](integer_to_bit_field.md)
