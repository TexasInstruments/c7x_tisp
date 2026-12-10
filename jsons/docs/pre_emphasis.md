# Pre-Emphasis

[Module User Guide](README.md) › [Filtering and time alignment](filtering_and_time_alignment.md)

## Overview

Pre-emphasis filter y[n] = x[n] - alpha * x[n-1] applied per channel; filter
state carries across frames.

![Magnitude response of the pre-emphasis filter: low frequencies are attenuated and high frequencies are boosted, more strongly for a larger alpha.](diagrams/pre-emphasis-response.svg)

```text
y[n] = x[n] − alpha × x[n − 1]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `alpha` | [0, 1] | 0.97 | Pre-emphasis coefficient, range [0, 1]. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

---

Previous: [Delay N-Channel](delay_n_channel.md) · Next: [Delay](delay.md)
