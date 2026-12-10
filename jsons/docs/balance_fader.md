# Balance Fader

[Module User Guide](README.md) › [Level and dynamics](level_and_dynamics.md)

## Overview

Distributes the signal level across a speaker layout from two controls:
`balance` (left/right) and `fade` (front/rear). Each channel is assigned a
speaker type, from which the module derives its gain. Separate modes control how
the LFE (subwoofer) channel responds.

![Speaker layout showing how balance and fade scale each speaker type](diagrams/balance-fader-speakers.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | As per `is_interleaved` |
| `out0` | Output signal | float32 | Same as `in0` | Same as `in0` |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `is_interleaved` | 0, 1 | 1 | Buffer layout<br>0 = planar<br>1 = interleaved.<br>See [Supported buffer layout types](module_concepts.md#supported-buffer-layout-types). |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `bypassMode` | 0, 1 | 0 | 0 = normal processing<br>1 = bypass (input copied to output unprocessed). |
| `balance` | [−1.0, 1.0] | 0.0 | Left/right position<br>−1 = full left<br>0 = centre<br>+1 = full right. |
| `fade` | [−1.0, 1.0] | 0.0 | Front/rear position<br>−1 = full rear<br>0 = centre<br>+1 = full front. |
| `channelConfig[c]` | [0, 20] | 0 | Speaker type of channel `c`; see [Speaker types](#speaker-types). |
| `sideGainFactor` | [0.0, 1.0] | 0.707 | Side-speaker response when fading to the rear<br>0.0 = follows the front speakers<br>1.0 = follows the rear speakers. |
| `lfeBalanceMode` | 0, 1, 2 | 0 | LFE response to `balance`<br>0 = UNAFFECTED (gain 1.0)<br>1 = PARTIAL (see `lfeBalanceGainFactor`)<br>2 = FULL (mean of the left and right gains: 0.707 at the centre, 0.5 at either end). |
| `lfeBalanceGainFactor` | [0.0, 1.0] | 0.707 | PARTIAL mode only. LFE gain at<br>`balance` = −1: 1.0<br>`balance` = 0: `lfeBalanceGainFactor`<br>`balance` = +1: 2 × `lfeBalanceGainFactor` − 1. |
| `lfeFaderMode` | 0, 1, 2, 3 | 0 | LFE response to `fade`<br>0 = UNAFFECTED (gain 1.0)<br>1 = AVERAGE (mean of front and rear)<br>2 = POSITION_BASED<br>3 = FULL (follows rear). |
| `lfeFaderGainFactor` | [0.0, 1.0] | 0.707 | POSITION_BASED mode only<br>0.0 = front-mounted subwoofer<br>1.0 = rear-mounted subwoofer. |

### Speaker types

| Speaker type | Gain |
| --- | --- |
| 0 = FRONT_LEFT<br>1 = FRONT_LEFT_TREBBLE<br>2 = FRONT_LEFT_MID<br>3 = FRONT_LEFT_WOOFER | left × front |
| 4 = FRONT_RIGHT<br>5 = FRONT_RIGHT_TREBBLE<br>6 = FRONT_RIGHT_MID<br>7 = FRONT_RIGHT_WOOFER | right × front |
| 8 = FRONT_CENTER | front |
| 9 = LOW_FREQUENCY_EFFECTS | set by the LFE modes |
| 10 = SIDE_LEFT<br>11 = SIDE_RIGHT | left / right × side |
| 12 = REAR_LEFT<br>13 = REAR_RIGHT | left / right × rear |
| 14 = TOP_FRONT_LEFT<br>15 = TOP_FRONT_RIGHT | left / right × front |
| 16 = TOP_MIDDLE_LEFT<br>17 = TOP_MIDDLE_RIGHT | left / right × mean of front and rear |
| 18 = TOP_REAR_LEFT<br>19 = TOP_REAR_RIGHT | left / right × rear |
| 20 = OVERHEAD | mean of front and rear |

## Notes

- `channelConfig` must follow the physical wiring order.
- Both controls use a constant-power law: at the centre each side is scaled by
  0.707 (−3 dB), so a corner speaker is at 0.5 (−6 dB) when `balance` and `fade`
  are both 0.

---

Previous: [Limiter](limiter.md) · Next: [Cascade Biquad](cascade_biquad.md)
