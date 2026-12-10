# Delay N-Channel (DRU, DDR-resident)

[Module User Guide](README.md) › [Filtering and time alignment](filtering_and_time_alignment.md)

## Overview

Internal DRU-based delay. Produced automatically by the DRU-offload rewrite for
large partitioned delays; not authored directly.

![Output is the input shifted later in time by the delay: a sample at index n appears at index n + D.](diagrams/delay-dru-shift.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64 | Unrestricted | Planar |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `pDelaySamples[c]` | — | 0 | Per-channel delay in samples [num_channels]. Value 0 = passthrough for that channel. |

## Notes

- Inserted automatically by the DRU-offload rewrite for large partitioned
  delays; do not use it directly.

---

Previous: [Smoothed Delay N Channel](smoothed_delay_n_channel.md) · Next: [Upsample](up_sample.md)
