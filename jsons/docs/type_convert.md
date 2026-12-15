# Type Convert

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Converts sample data between fixed-point integer and floating-point formats. It
can be placed anywhere in the signal chain where two connected modules use
different data types.

| Input | Output |
| --- | --- |
| int16 (Q15), int32 (Q23 or Q31) | float32, float64 |
| float32, float64 | int16 (Q15), int32 (Q23 or Q31) |

A common example is the boundary with integer audio hardware, shown below.

![Example: ADC integers converted to float32, processed, and converted back to integers for the DAC](diagrams/type-convert-q.svg)

```text
float = integer / 2^n          integer = round(float × 2^n)
```

where `n` = 31 for Q31, 23 for Q23 and 15 for int16.

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | int16, int32, float32 or float64 | Unrestricted | Interleaved or planar |
| `out0` | Converted signal | As per `output_dtype` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `output_dtype` | int16<br>int32<br>float32<br>float64 | float32 | Output data type. Must form a supported conversion with the input data type. |
| `test_q31` | 0, 1 | 1 | Scaling of int32 data<br>0 = Q23 (24-bit data in a 32-bit word)<br>1 = Q31 (full 32-bit range). |

## RunTime Tuning Parameters

None.

## Notes

- Conversions between two integer types or between two floating-point types are
  not supported.
- `test_q31` must match the format of the connected hardware. Q31 and Q23 differ
  by a factor of 256 (48 dB).

---

Previous: [Matrix Transpose](mat_trans.md)
