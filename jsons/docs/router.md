# Router

[Module User Guide](README.md) › [Routing and data handling](routing_and_data_handling.md)

## Overview

Builds each output channel from one selected input channel, or leaves it
silent. Used to reorder, select, duplicate or silence channels, and to change
the channel count. Channels are copied, never mixed.

![Each output channel copies the input channel named in config; config = −1 gives a silent output](diagrams/router-map.svg)

```text
out[j] = in[config[j]]    when 0 ≤ config[j] ≤ input channels − 1
out[j] = 0                when config[j] = −1
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | [1, 32] | As per `is_interleaved` |
| `out0` | Routed signal | float32 | `num_out_channels` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `num_out_channels` | [1, 16] | 8 | Number of output channels; equal to the length of `config`. |
| `is_interleaved` | 0, 1 | 1 | Buffer layout<br>0 = planar<br>1 = interleaved.<br>See [Supported buffer layout types](module_concepts.md#supported-buffer-layout-types). |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `config[j]` | −1, or [0, input channels − 1] | `config[j] = j` | Index of the input channel copied to output `j`<br>−1 = output `j` is silent (all samples 0). |

## Notes

- A repeated index sends one input to several outputs. An input whose index does
  not appear is dropped.
- Any other index outside [0, input channels − 1] is an error: the node is not
  created, or the runtime update is refused and the previous `config` stays.

---

Previous: [Inverse Real FFT 1D Batched](ifftr1dBatched.md) · Next: [Split](split.md)
