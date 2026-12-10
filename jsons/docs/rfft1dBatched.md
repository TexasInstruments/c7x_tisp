# Real FFT 1D Batched

[Module User Guide](README.md) › [Frequency domain](frequency_domain.md)

## Overview

Computes one real-input FFT per channel, converting each block of N time-domain
samples into complex frequency bins. `out_mode` selects how many bins are
stored per channel.

![Real FFT of each channel, and the bins stored for each out_mode](diagrams/rfft.svg)

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `in0` | Time-domain signal, `N` samples per channel | float32 | Unrestricted | Planar |
| `out0` | Spectrum, bins as per `out_mode` | Complex float32, interleaved real and imaginary parts | Same as `in0` | Planar |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `out_mode` | 0, 1 | 0 | Bins per channel on `out0`<br>0 = half spectrum: bins 0 to N/2 (N/2 + 1 bins)<br>1 = full spectrum: bins 0 to N − 1 (N bins); bin N − k is the complex conjugate of bin k. |

## RunTime Tuning Parameters

None.

---

Previous: [Delay N-Channel](delay_n_channel.md) · Next: [Inverse Real FFT 1D Batched](ifftr1dBatched.md)
