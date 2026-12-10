# N-Channel Gain Trim

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Applies a per-channel gain (the trim) and a single master gain common to all
channels. The trim is normally set once to calibrate the speakers; the master
gain acts as the system volume. Changing the master gain does not alter the
level relationship between channels.

![Per-channel trim, one master gain, and outputs whose relative levels are preserved](diagrams/gain-trim-flow.svg)

```text
out[c][n] = master_gain × gains[c] × in[c][n]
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
| `master_gain` | [0.001, 1000] | 1.0 | Linear gain applied equally to all channels. |
| `gains[c]` | [0.001, 1000] | 1.0 | Linear trim for channel `c`, one entry per channel. |

---

Previous: [N-Channel Gain](gain_nch.md) · Next: [N-Channel Mute](mute_nch.md)
