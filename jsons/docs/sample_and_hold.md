# Sample And Hold

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Multichannel sample and hold: a nonzero trigger takes the input sample as the
channel's new held value, and the output is the held value. Held values carry
across frames and start at 0.

![The output holds the value the signal had at the last nonzero trigger and keeps it until the next trigger.](diagrams/sample-hold.svg)

```text
held[c] = in0[c][n]   if trigger[c][n] ≠ 0
out[c][n] = held[c]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Signal to sample | int16, int32, float32, float64, int8, uint8, uint16, uint32, int64, uint64 | Unrestricted | As per `is_interleaved` |
| `in1` | Trigger, a signed or unsigned integer of the data width (int32/uint32 for float32, int64/uint64 for float64), 1 or num_channels channels and 1 or num_samples samples; nonzero takes the input | int16, int32, int8, uint8, uint16, uint32, int64, uint64 | Unrestricted | As per `is_interleaved` |
| `out0` | Held value per channel and sample | Same as `in0` | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## Notes

- Held values carry across frames and start at 0.
- The trigger has 1 or `num_channels` channels and 1 or `num_samples` samples.

---

Previous: [Conditional Replace](conditional_replace.md) · Next: [Table Lookup](table_look_up.md)
