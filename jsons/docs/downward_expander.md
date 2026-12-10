# Downward Expander

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Multi-channel downward expander with soft knee, attack/release smoothing and
hold time. float32 only. Interleaved layout only.

![Static curve: above the threshold the level is unchanged; below it the level drops faster than the input by the ratio. The knee width rounds the corner at the threshold.](diagrams/expander-curve.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | Interleaved |
| `out0` | Output signal | Same as `in0` | Same as `in0` | Same as `in0` |

State retained between processing blocks: yes.

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `bypassMode` | 0, 1 | 0 | Bypass mode: 0 applies processing, 1 copies input to output.<br>0 = Normal<br>1 = Bypass |
| `pThresholdDb[c]` | [−30, 0] | −20 | Expansion threshold in dB, one value per channel [num_channels]. Must be <= 0.0 per channel. |
| `pRatio[c]` | [1, 10] | 2 | Expansion ratio, one value per channel [num_channels]. Must be >= 1.0 per channel. |
| `pKneeWidthDb[c]` | [0, 15] | 6 | Soft knee width in dB, one value per channel [num_channels]. 0.0 = hard knee. Must be >= 0.0 per channel. |
| `pAttackCoeff[c]` | [0.1, 0.9] | 0.5 | One-pole attack smoothing coefficient, one value per channel [num_channels]. Range [0.0, 1.0]. |
| `pReleaseCoeff[c]` | [0.1, 0.9] | 0.5 | One-pole release smoothing coefficient, one value per channel [num_channels]. Range [0.0, 1.0]. |
| `pHoldSamples[c]` | [0, 8] | 0 | Hold time in samples, one value per channel [num_channels]. Range [0.0, 16777215.0]; the hold lasts floor(value) samples, 0 disables it. |

## Notes

- float32 only. Interleaved layout only.

---

Previous: [Asymmetric Limiter](asymmetric_limiter.md) · Next: [Gain Offset](gain_offset.md)
