# Cascade Biquad

[Module User Guide](README.md) › [Filtering and time alignment](filtering_and_time_alignment.md)

## Overview

IIR filter built from N second-order sections (biquads) connected in series,
where N = `num_stages`. Used for equalisation and crossovers. The same filter
is applied to every channel.

![Biquad stages in series, and the typical responses of a single stage](diagrams/biquad-cascade.svg)

Each stage implements:

```text
H(z) = (b0 + b1·z⁻¹ + b2·z⁻²) / (1 + a1·z⁻¹ + a2·z⁻²)

y[n] = b0·x[n] + b1·x[n−1] + b2·x[n−2] − a1·y[n−1] − a2·y[n−2]
```

where `x` and `y` are the input and output of the stage.

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Input signal | float32 | Unrestricted | Interleaved |
| `out0` | Output signal | float32 | Same as `in0` | Same as `in0` |

State retained between processing blocks: filter history, 4 values per stage
and channel for DF1 and 2 for the other forms.

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `num_stages` | [1, 16] | 1 | Number of cascaded stages. Each stage contributes up to 12 dB/octave of slope. |
| `biquad_form` | 0, 1, 2, 3 | 1 | Filter structure<br>0 = TI form (TIF)<br>1 = direct form I (DF1)<br>2 = direct form II (DF2)<br>3 = transposed direct form II (TDF2). |

## RunTime Tuning Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `bypassMode` | 0, 1 | 0 | 0 = normal processing<br>1 = bypass (input copied to output unprocessed). |
| `coeffs[s]` | — | 1, 0, 0, 0, 0 | Coefficients `[b0, b1, b2, a1, a2]` of stage `s`. The default is a pass-through. |

## Notes

- The filter state is cleared when new coefficients are loaded and when
  `bypassMode` returns to 0.
- With `biquad_form` = 0 (TIF), `b0` must be non-zero in every stage.

---

Previous: [Balance Fader](balance_fader.md) · Next: [FIR Filter](fir.md)
