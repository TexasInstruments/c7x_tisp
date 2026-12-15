# Sinusoid Generator

[Module User Guide](README.md) › [Signal generators](signal_generators.md)

## Overview

Generates a sine wave on one channel, gliding from startFrequency to
targetFrequency over smoothingTime.

![A sine wave whose frequency glides from the start frequency to the target frequency over the smoothing time, then stays at the target frequency.](diagrams/sinusoid-glide.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `out0` | Output signal | float32 | Per `num_channels` | Planar |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `startPhase` | — | 0 | Phase of the first sample, in degrees. |
| `smoothingTime` | [0, 100000] | 0 | Time to glide from startFrequency to targetFrequency, in ms. 0 starts at targetFrequency. |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate in Hz. |
| `executionMode` | 0, 1 | 1 | 0: scalar kernel, 1: vector kernel.<br>0 = SCALAR<br>1 = VECTOR |
| `startFrequency` | [0.01, 96000] | 1000 | Frequency of the first sample, in Hz. Ignored when smoothingTime is 0. |
| `targetFrequency` | [0.01, 96000] | 1000 | Frequency the signal glides to, in Hz. |
| `num_samples` | [1, 65535] | 256 | Samples in the output frame (one channel). |

## Notes

- The output is a single channel.

---

Previous: [Pulse Generator](pulse_generator.md) · Next: [White Noise Generator](white_noise.md)
