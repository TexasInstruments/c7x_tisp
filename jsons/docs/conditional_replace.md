# Conditional Replace

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Per-channel conditional replacement: where a sample compares true against its
channel's constant, it is replaced by that channel's replacement value;
otherwise it passes through.

![Samples that do not satisfy the comparison pass unchanged; samples that do are replaced by the replacement value.](diagrams/conditional-replace-curve.svg)

```text
out[c][n] = replace[c]   if in[c][n] <op> constant[c]
out[c][n] = in[c][n]     otherwise
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | int32 | Unrestricted | Planar |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `pCompareType[c]` | 0, 1, 2, 3, 4, 5 | 0 | Per-channel compare operator applied as sample (op) constant: 0 ==, 1 !=, 2 <, 3 <=, 4 >, 5 >=.<br>0 = ==<br>1 = !=<br>2 = <<br>3 = <=<br>4 = ><br>5 = >= |
| `pConstValue[c]` | — | 0 | Per-channel constant that each sample is compared against. |
| `pReplaceValue[c]` | — | 0 | Per-channel value written in place of a sample when the comparison is true. |

---

Previous: [Type Convert](type_convert.md) · Next: [Sample And Hold](sample_and_hold.md)
