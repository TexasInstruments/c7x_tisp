# Delay N-Channel

[Module User Guide](README.md) › [Filtering and time alignment](filtering_and_time_alignment.md)

## Overview

Delays each channel by its own whole number of samples, set by
`delay_size[c]`. Sample values are not changed. The delay line starts at zero,
so the first `delay_size[c]` output samples of channel `c` are zero.

![An impulse at n = 0 leaves each channel delay_size[c] samples later](diagrams/delay-nch.svg)

```text
out[c][n] = in[c][n − delay_size[c]]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | float32 | Same as `in0` | Same as `in0` |

State retained between processing blocks: delay line contents.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `delay_size[c]` | ≥ 0 samples | 0 | Delay of channel `c`<br>0 = no delay. |
| `mode` | 0, 1 | 0 | 0 = linear delay line<br>1 = circular buffer, more efficient for long delays (buffer size must be a power of two, minimum 512 bytes). |
| `is_interleaved` | 0, 1 | 1 | Buffer layout<br>0 = planar<br>1 = interleaved.<br>See [Supported buffer layout types](module_concepts.md#supported-buffer-layout-types). |

## RunTime Tuning Parameters

None.

---

Previous: [FIR Filter](fir.md) · Next: [Real FFT 1D Batched](rfft1dBatched.md)
