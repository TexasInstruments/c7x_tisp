# Inverse Real FFT 1D Batched

[Module User Guide](README.md) › [Frequency domain](frequency_domain.md)

## Overview

Computes one inverse real FFT per channel, converting complex frequency bins
into N real time-domain samples. `in_mode` selects how many bins the input
holds per channel.

![Inverse real FFT of each channel, and the bins expected for each in_mode](diagrams/ifftr.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Spectrum, bins as per `in_mode` | Complex float32, interleaved real and imaginary parts | Unrestricted | Planar |
| `out0` | Time-domain signal, `N` samples per channel | float32 | Same as `in0` | Planar |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `in_mode` | 0, 1 | 0 | Bins per channel on `in0`<br>0 = half spectrum: bins 0 to N/2 (N/2 + 1 bins)<br>1 = full spectrum: bins 0 to N − 1 (N bins). |

## RunTime Tuning Parameters

None.

---

Previous: [Real FFT 1D Batched](rfft1dBatched.md) · Next: [Router](router.md)
