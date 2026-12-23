"""
TISP MultiplexerSmooth model: the MultiplexerSmooth node reference and its crossfade gain tables.
"""

import numpy as np


def calc_smoothed_samples(num_samples, sample_rate, fade_time):
    """Number of samples faded after a source change: min(sampleRate * fadeTime / 1000, numSamples)."""
    return min(int((sample_rate * fade_time) / 1000), int(num_samples))


def generate_fade_gains(smoothed_samples):
    """Return (fade_in, fade_out): the sin / cos crossfade gain tables, smoothed_samples elements each."""
    if smoothed_samples == 1:
        return np.array([0.0]), np.array([1.0])
    i = np.arange(smoothed_samples)
    angle = i * np.pi / (2 * max(smoothed_samples - 1, 1))
    return np.sin(angle), np.cos(angle)


class MultiplexerSmooth:
    """Model of the MultiplexerSmooth node: one of several inputs is routed to the output; after the source
    changes, the leading smoothed_samples samples crossfade from the previously routed samples.

    One exec() call takes one array per input, in the node's layout: [num_samples, channels] when
    is_interleaved, else [channels, num_samples]. set_src_index() mirrors the node's kSrcIndex runtime
    parameter: an out-of-range index is rejected and the current source stays. The model keeps the history of
    the routed samples between exec() calls.
    """

    def __init__(
        self,
        *,
        is_interleaved,
        num_inputs,
        num_samples,
        num_channels,
        sample_rate,
        fade_time,
        current_idx=0,
        **_,
    ):
        self.is_interleaved = bool(is_interleaved)
        self.numInputs = int(num_inputs)
        self.numSamples = int(num_samples)
        self.numChannels = int(num_channels)
        self.smoothedSamples = calc_smoothed_samples(
            self.numSamples, sample_rate, fade_time
        )
        self.fadeIn, self.fadeOut = generate_fade_gains(self.smoothedSamples)
        self.currentIdx = int(current_idx) if 0 <= current_idx < self.numInputs else 0
        self.prevIdx = self.currentIdx
        shape = (
            (self.smoothedSamples, self.numChannels)
            if self.is_interleaved
            else (self.numChannels, self.smoothedSamples)
        )
        self.history = np.zeros(shape)

    def set_src_index(self, idx):
        """Select the routed source; an invalid index is ignored like the node's setParams."""
        if 0 <= idx < self.numInputs:
            self.currentIdx = int(idx)

    def _fade(self, x):
        """Crossfade the leading smoothed_samples samples of x with the history."""
        s = self.smoothedSamples
        if self.is_interleaved:
            return x[:s, :] * self.fadeIn[:, None] + self.history * self.fadeOut[:, None]
        return x[:, :s] * self.fadeIn[None, :] + self.history * self.fadeOut[None, :]

    def exec(self, *inputs):
        x = np.asarray(inputs[self.currentIdx])
        s = self.smoothedSamples

        if self.prevIdx == self.currentIdx or s == 0:
            out = x.copy()
        else:
            faded = self._fade(x).astype(x.dtype)
            if self.is_interleaved:
                out = np.concatenate([faded, x[s:, :]], axis=0)
            else:
                out = np.concatenate([faded, x[:, s:]], axis=1)

        if s:
            self.history = (x[:s, :] if self.is_interleaved else x[:, :s]).astype(
                np.float64
            )
        self.prevIdx = self.currentIdx
        return out
