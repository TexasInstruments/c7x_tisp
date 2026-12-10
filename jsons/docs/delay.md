# Delay

[Module User Guide](README.md) › [Filtering and time alignment](filtering_and_time_alignment.md)

## Overview

delay.

![Output is the input shifted later in time by the delay: a sample at index n appears at index n + D.](diagrams/delay-shift.svg)

```text
out[c][n] = in[c][n − D]
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `mode` | [0, 1] | 0 | Delay algorithm. 0 = Linear (shift-register delay line); 1 = Circular (ring-buffer delay line, buffer rows are a power-of-2 number of samples, minimum 512). |
| `delayMode` | [0, 2] | 0 | Unit of delaySize. 0 = samples; 1 = frames (blockDelay, delay = delaySize * num_samples); 2 = msec (delay read from Delay (msec), converted with the sampling rate). |
| `delaySize` | [0, 4294967295] | 0 | Delay applied to every channel, in samples (in frames when Delay Unit is 1); ignored when Delay Unit is msec. |
| `delayMs` | [0, 1e+06] | 0 | Delay in milliseconds, read only when Delay Unit is msec; converted to floor(delayMs * samplingRate / 1000) samples. |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate in Hz, read only when Delay Unit is msec. |
| `is_interleaved` | 0, 1 | 1 | Data layout. 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

---

Previous: [Pre-Emphasis](pre_emphasis.md) · Next: [Smoothed Delay N Channel](smoothed_delay_n_channel.md)
