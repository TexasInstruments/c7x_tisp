# Effect Blend

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Crossfades a dry and a wet signal with smoothed gains set by mix and mixType.

![Dry and wet gains against mix for the two gain laws: constant amplitude uses 1 − mix and mix, constant energy uses their square roots.](diagrams/effect-blend-gains.svg)

```text
out = dryGain × in0 + wetGain × in1

mixType 0: dryGain = 1 − mix,       wetGain = mix
mixType 1: dryGain = sqrt(1 − mix), wetGain = sqrt(mix)
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Dry (unprocessed) signal | float32, float64 | Unrestricted | As per `is_interleaved` |
| `in1` | Wet (effect) signal | float32, float64 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `samplingRate` | [1, 192000] | 48000 | Sampling rate in Hz, used to convert smoothingTime to a one-pole coefficient. |
| `is_interleaved` | 0, 1 | 1 | 0 = planar [channels, samples], 1 = interleaved [samples, channels]. |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `mix` | [0, 1] | 0 | Mix level in [0, 1]: 0 is all dry, 1 is all wet. |
| `mixType` | 0, 1 | 0 | Gain law: 0 = constant amplitude (1-mix, mix), 1 = constant energy (sqrt(1-mix), sqrt(mix)). |
| `smoothingTime` | [0, 1000] | 10 | One-pole smoothing time constant of the gains. 0 applies the targets at once. |

## Notes

- The gains are smoothed, so changing `mix` does not click.

---

Previous: [Panning](panning.md) · Next: [Cascade Biquad](cascade_biquad.md)
