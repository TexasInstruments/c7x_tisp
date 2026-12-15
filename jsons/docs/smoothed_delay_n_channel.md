# Smoothed Delay N Channel

[Module User Guide](README.md) › [Filtering and time alignment](filtering_and_time_alignment.md)

## Overview

Per-channel delay in whole samples that cross-fades from the old delay to a new
one when a delay changes, so a change never jumps. Linear or circular delay
lines; maximum 64 channels.

![Signal flow of Smoothed Delay N Channel](diagrams/smoothed-delay-n-channel-flow.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `mode` | 0, 1 | 0 | Delay line type. 0 = Linear (history shifted every frame, suits short delays); 1 = Circular (power-of-two ring per channel). Same output, different memory and cycles. |
| `delayUnit` | 0, 1 | 0 | Unit of the max delay and every delay: 0 = samples (uint32 pDelay), 1 = ms (float pDelay). |
| `maxDelaySamples` | [0, 48000] | 128 | Longest delay any channel can take, in samples (at most 48000); used when Delay Unit is samples. Sizes the delay state. |
| `maxDelayMs` | [0, 1000] | 0 | Longest delay any channel can take, in ms; used when Delay Unit is ms. In samples it must not exceed 48000. |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate in Hz; converts smoothingTime to samples. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `smoothingTime` | [0, 10000] | 0 | Cross-fade time constant in ms (one-pole). 0 applies a new delay at the next frame. |
| `bypassMode` | 0, 1 | 0 | Bypass mode: 0 applies processing, 1 copies input to output.<br>0 = Normal<br>1 = Bypass |
| `pDelay[c]` | [0, 48000] | 0 | Target delay per channel [num_channels] in samples, each at most Max Delay. A change cross-fades from the running delay. |
| `pDelayMs[c]` | [0, 48000] | 0 | Target delay per channel [num_channels] in Msec, each at most Max Delay. A change cross-fades from the running delay. |

## Notes

- Maximum 64 channels.
- A change of delay cross-fades from the old delay to the new one, so the output
  never jumps.
- Linear and circular modes give the same output with different memory use and
  cycle cost.

---

Previous: [Delay](delay.md) · Next: [Delay N-Channel (DRU, DDR-resident)](delay_dru.md)
