# Limiter

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Limits the level of each channel to a threshold: above the threshold the output
level is held constant. Gain changes are smoothed by attack and release
coefficients. All RunTime Tuning Parameters are set per channel.

![Limiter transfer curve for a hard and a soft knee at a -6 dB threshold](diagrams/limiter-transfer-curve.svg)

![Limiter gain response to a loud passage for fast and slow attack and release](diagrams/limiter-attack-release.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | float32 | Same as `in0` | Same as `in0` |

State retained between processing blocks: gain envelope.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | Buffer layout<br>0 = planar<br>1 = interleaved.<br>See [Supported buffer layout types](module_concepts.md#supported-buffer-layout-types). |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `bypassMode` | 0, 1 | 0 | 0 = normal processing<br>1 = bypass (input copied to output unprocessed). |
| `threshold_db[c]` | [−20, 0] dB | −6 | Level above which the signal is limited. |
| `knee_width_db[c]` | [0, 15] dB | 6 | Width of the transition region, centred on the threshold<br>0 = hard knee. |
| `attack_coeff[c]` | [0.1, 0.9] | 0.9 | Smoothing applied when gain is reduced<br>0.1 = fast<br>0.9 = slow. |
| `release_coeff[c]` | [0.1, 0.9] | 0.9 | Smoothing applied when gain is restored<br>0.1 = fast<br>0.9 = slow. |

## Notes

- **Automatic make-up gain** is applied so that a full-scale input produces a
  full-scale output. Signals below the threshold are therefore raised, by 6 dB
  with the default settings.
- Setting `bypassMode` back to 0 resets the gain envelope.

---

Previous: [N-Channel Mute](mute_nch.md) · Next: [Balance Fader](balance_fader.md)
