# White Noise Generator

[Module User Guide](README.md) › [Signal generators](signal_generators.md)

## Overview

Generates uncorrelated white noise per channel, uniform in [-range, +range].

![Each output sample is an independent uniform random value between −range and +range.](diagrams/white-noise.svg)

```text
−range ≤ out[c][n] ≤ +range   (uniform)
```

## Pins

| Pin | Description | Data type | Channels | Layout |
| --- | --- | --- | --- | --- |
| `out0` | Output signal | float32 | Per `num_channels` | Planar |

## Build Time Configurations

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `num_channels` | [1, 65535] | 1 | Number of output channels. |
| `num_samples` | [1, 65535] | 1024 | Samples per channel in the output frame. |
| `seed` | [0, 4294967295] | 42 | Initial 32-bit LCG seed of channel 0. Any value, including 0, is valid; other channels follow at fixed spacing. |
| `range` | [0, 1000] | 1 | Output noise is in [-range, +range]. |

## Notes

- The noise is uncorrelated between channels.

---

Previous: [Sinusoid Generator](sinusoid_generator.md)
