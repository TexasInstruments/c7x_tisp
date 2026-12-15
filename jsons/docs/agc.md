# AGC

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Adjusts the gain to hold the output near a target level, within the set gain and
attenuation limits.

![Signal flow of AGC](diagrams/agc-flow.svg)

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
| `currentGain` | [0, 1000] | 1 | Initial linear output gain. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `targetLevel` | [−50, 50] | −20 | Target output level in dB. |
| `maxAttenuation` | [0, 1000] | 100 | Maximum attenuation in dB. |
| `maxGain` | [0, 50] | 12 | Maximum gain in dB. |
| `ratio` | [1, 100] | 10 | Compression ratio in dB/dB. |
| `activationThreshold` | [−100, 0] | −50 | Level in dB below which the gain is held, or recovers to 0 dB when recovery is enabled. |
| `smoothingTime` | [1, 5000] | 100 | Time constant of the energy and gain smoothing in ms. |
| `enableRecovery` | 0, 1 | 1 | Below the activation threshold the gain slews back to 0 dB (1) or is held (0).<br>0 = Hold gain<br>1 = Recover to 0dB |
| `recoveryRate` | [0, 100] | 2.4 | Rate at which the gain recovers to 0 dB, in dB/s. |

## Notes

- Below `activationThreshold` the gain is held, or slews back to 0 dB at
  `recoveryRate` when `enableRecovery` is 1.
- The gain is limited to `maxGain` (boost) and `maxAttenuation` (cut).

---

Previous: [Balance Fader](balance_fader.md) · Next: [Asymmetric Limiter](asymmetric_limiter.md)
