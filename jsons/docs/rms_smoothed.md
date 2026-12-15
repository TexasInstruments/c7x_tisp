# RMS Smoothed

[Module User Guide](README.md) › [Analysis and detection](analysis_and_detection.md)

## Overview

Smoothed RMS of a block, pooled over all channels: one value per block, lowpass-
filtered across blocks.

![Per-block RMS values form a staircase; the output follows them through a lowpass filter, so it changes gradually from block to block.](diagrams/rms-smoothed.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32, float64 | Unrestricted | Planar |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate of the input in Hz. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `smoothingTime` | [0, 10000] | 100 | Time constant of the RMS smoothing filter in ms. |

---

Previous: [Peak Absolute Value](peak_absolute_value.md) · Next: [Pulse Generator](pulse_generator.md)
