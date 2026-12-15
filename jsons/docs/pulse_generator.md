# Pulse Generator

[Module User Guide](README.md) › [Signal generators](signal_generators.md)

## Overview

Generates a periodic rectangular pulse train on one channel: 1.0 for onTime ms
of every period, else 0.0.

![A rectangular pulse train: the output is 1.0 for onTime at the start of every period and 0.0 for the rest.](diagrams/pulse-train.svg)

```text
out[n] = 1.0 for onTime of each period, otherwise 0.0
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `out0` | Output signal | float32 | Per `num_channels` | Planar |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate in Hz, used to convert period and onTime to samples. |
| `num_samples` | [1, 65535] | 1024 | Samples in the output frame (one channel). |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `period` | [0, 10000] | 10 | Total period of the pulse in ms, rounded to the nearest sample (at least 1 sample). |
| `onTime` | [0, 10000] | 5 | Duration of the 1.0 part of each period in ms; onTime >= period gives a constant 1.0. |
| `isOn` | 0, 1 | 1 | 1 runs the pulse; 0 finishes the current period, then outputs 0.0.<br>0 = Stop<br>1 = Run |

## Notes

- `onTime` ≥ `period` gives a constant 1.0.
- `period` is rounded to the nearest sample, and is at least one sample.

---

Previous: [RMS Smoothed](rms_smoothed.md) · Next: [Sinusoid Generator](sinusoid_generator.md)
