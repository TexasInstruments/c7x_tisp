# Module concepts

[Module User Guide](README.md) › Module concepts

This page defines the processing model, conventions and notation used on every
module page.

## Module model

![A module with input and output pins, Build Time Configurations, RunTime Tuning Parameters and retained state](diagrams/module-model.svg)

A module transforms the signals on its input pins into the signals on its
output pins, one block at a time. Each call reads one block from every input pin
and writes one block to every output pin. A block holds `N` samples of each
channel.

Two classes of parameter control a module:

| Class | When set | Examples |
| --- | --- | --- |
| Build Time Configurations | When the signal chain is built. Fixed while it runs. | Buffer layout, data types, filter order, delay lengths, pin counts |
| RunTime Tuning Parameters | At any time while the signal chain runs. | Gains, thresholds, filter coefficients, channel routing, mute and bypass |

A module may also hold state, such as filter history or a delay line, that it
carries from one block to the next. The module page names that state below the
pin table.

## Supported buffer layout types

A multi-channel block is stored in one of two layouts. In the **interleaved**
layout the channel index varies fastest, so the samples of all channels at one
time index are adjacent. In the **planar** layout the sample index varies
fastest, so the samples of each channel are contiguous.

![Interleaved and planar memory order of four channels by three samples](diagrams/buffer-layouts.svg)

An input pin must use the same layout as the output pin that drives it.
[Matrix Transpose](mat_trans.md) converts between the two.

## Processing behaviour

- **Parameter updates.** A change to a RunTime Tuning Parameter takes effect
  from the next block. It is applied as a step unless the module page
  describes a transition, such as the fade of [N-Channel Mute](mute_nch.md).
- **Bypass.** In modules with a `bypassMode` parameter, `bypassMode` = 1 copies
  the input to the output unchanged.
- **Block order.** A module with state carries it from one block to the next,
  so blocks must be processed in sequence.

## Notation

| Symbol | Meaning |
| --- | --- |
| `c` | Channel index, from 0. |
| `n` | Sample index within a block, from 0. |
| `N` | Number of samples per channel in a block. |
| `fs` | Sample rate, in Hz. |
| `in[c][n]`, `out[c][n]` | Sample `n` of channel `c` at the input or output pin. |

Symbols used by a single module are defined on that module's page.
