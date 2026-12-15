# Clipping Detector

[Module User Guide](README.md) › [Analysis and detection](analysis_and_detection.md)

## Overview

Per-channel clipping flag. Tracks the peak level of each frame with an
attack/release envelope and outputs 1 for a channel while the envelope is at or
above the threshold (and for the hold time after it). float32 only; planar or
interleaved.

![The envelope of the frame peak crosses the threshold, the flag turns on, and it stays on for the hold time after the envelope falls back below.](diagrams/clipping-flag.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Set by `int32` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate of the input in Hz. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `thresholdDb` | [−100, 20] | 0 | Clipping threshold in dB full scale. |
| `attackTime` | [0, 1] | 0.005 | Attack time constant in seconds; 0 makes the envelope jump to the peak. |
| `releaseTime` | [0, 10] | 0.1 | Release time constant in seconds. |
| `holdTime` | [0, 10] | 0 | Time the flag stays on after the last clipping frame, in seconds; 0 means no hold. |

## Notes

- float32 only. The output is 1 for a channel while its envelope is at or above
  `thresholdDb`, and for `holdTime` after it.
- `attackTime` = 0 makes the envelope jump to the peak; `holdTime` = 0 means no
  hold.

---

Previous: [Threshold Detector](threshold_detector.md) · Next: [Envelope Detector](envelope_detector.md)
