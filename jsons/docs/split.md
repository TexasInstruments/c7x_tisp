# Split

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Divides one multi-channel input into 2 to 8 outputs, so that groups of channels
can be processed separately. Channels are assigned to outputs in order. No
sample values are changed.

![Eight input channels divided into outputs of 2, 4 and 2 channels](diagrams/split.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out<i>` | Channel group `i`, one pin per output, `i` in [0, `num_outputs` − 1] | float32 | `out_channels_list[i]` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `num_outputs` | [2, 8] | 2 | Number of outputs. |
| `out_channels_list[i]` | ≥ 0 | 1 | Number of channels on output `i`. The sum must equal the input channel count. |
| `is_interleaved` | 0, 1 | 1 | Buffer layout<br>0 = planar<br>1 = interleaved.<br>See [Supported buffer layout types](module_concepts.md#supported-buffer-layout-types). |

## RunTime Tuning Parameters

None.

---

Previous: [Router](router.md) · Next: [Concat](concat.md)
