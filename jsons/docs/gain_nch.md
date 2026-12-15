# N-Channel Gain

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Applies an independent linear gain to each channel. Channels are processed
independently and are never mixed.

![Each input channel is multiplied by its own gain and drives its own output](diagrams/gain-block.svg)

```text
out[c][n] = gains[c] × in[c][n]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | float32 | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | Buffer layout<br>0 = planar<br>1 = interleaved.<br>See [Supported buffer layout types](module_concepts.md#supported-buffer-layout-types). |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `bypassMode` | 0, 1 | 0 | 0 = normal processing<br>1 = bypass (input copied to output unprocessed). |
| `gains[c]` | [0.01, 1000] | 1.0 | Linear gain for channel `c`, one entry per channel<br>1.0 = unity. |

---

Next: [N-Channel Gain Trim](gain_nch_trim.md)
