# Signal generators

[Module User Guide](README.md) › Signal generators

Modules that produce a signal without an input.

| Module | Function |
| --- | --- |
| [Pulse Generator](pulse_generator.md) | Generates a periodic rectangular pulse train on one channel: 1.0 for onTime ms of every period, else 0.0. |
| [Sinusoid Generator](sinusoid_generator.md) | Generates a sine wave on one channel, gliding from startFrequency to targetFrequency over smoothingTime. |
| [White Noise Generator](white_noise.md) | Generates uncorrelated white noise per channel, uniform in [-range, +range]. |
