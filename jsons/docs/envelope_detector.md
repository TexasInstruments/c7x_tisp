# Envelope Detector

[Module User Guide](README.md) › [Analysis and detection](analysis_and_detection.md)

## Overview

Follows the signal magnitude with separate attack (rising) and release (falling)
time constants.

![The envelope follows the magnitude of a tone burst: it rises quickly at the attack time constant and decays slowly at the release time constant.](diagrams/envelope-response.svg)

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
| `attackTime` | [1e−05, 10] | 0.002 | Attack time constant in seconds. Tracks a rising magnitude. |
| `releaseTime` | [1e−05, 10] | 0.1 | Release time constant in seconds. Tracks a falling magnitude. |

---

Previous: [Clipping Detector](clipping_detector.md) · Next: [Frame Statistics](frame_statistics.md)
