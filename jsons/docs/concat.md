# Concat

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Joins 2 to 8 multi-channel inputs into one output carrying all of their
channels. Channels are placed side by side in input order; they are not mixed.

![Inputs of 2, 4 and 2 channels joined into one 8-channel output](diagrams/concat.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in<i>` | Input signal `i`, one pin per input, `i` in [0, `num_inputs` − 1] | float32 | Unrestricted | As per `is_interleaved`, the same on every input |
| `out0` | Joined signal | float32 | Sum of the input channel counts | Same as the inputs |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `num_inputs` | [2, 8] | 2 | Number of inputs. The channel count of each input is taken from its signal. |
| `is_interleaved` | 0, 1 | 1 | Buffer layout<br>0 = planar<br>1 = interleaved.<br>See [Supported buffer layout types](module_concepts.md#supported-buffer-layout-types). |

## RunTime Tuning Parameters

None.

## Notes

- All inputs must have the same number of samples per channel.

---

Previous: [Split](split.md) · Next: [Matrix Transpose](mat_trans.md)
