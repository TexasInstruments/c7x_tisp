# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: Apache-2.0
"""Reference model of the sample multiplexer (one source for the TISP test vectors and the TVM pyeval).

Per frame of N signals, each C channels x L samples, and one control row of L int32 values:
    k[n]       = min(max(ctrl[n], 0), N - 1)
    out[c, n]  = in_k[n][c, n]          for every channel c
Samples are copied, never computed, so the output is bit-exact to the selected signal. The node keeps no state.
"""

import numpy as np

INT32_MIN = np.iinfo(np.int32).min
INT32_MAX = np.iinfo(np.int32).max


class SampleMultiplexer:
    """Reference model of the sampleMultiplexer node (per-sample pick of one of N signals)."""

    def __init__(self, *, num_samples, num_channels, num_inputs, in_dtype="float32"):
        self.num_samples = int(num_samples)
        self.num_channels = int(num_channels)
        self.num_inputs = int(num_inputs)
        self.in_dtype = np.dtype(in_dtype)

    def exec(self, *inputs):
        """Pick, for every sample, the signal the control selects.

        inputs[0] .. inputs[N - 1] are the signals (C x L); inputs[N] is the control (1 x L or L).
        """
        signals = np.stack([np.asarray(x, dtype=self.in_dtype) for x in inputs[: self.num_inputs]])
        ctrl = np.asarray(inputs[self.num_inputs]).reshape(-1).astype(np.int64)
        k = np.clip(ctrl, 0, self.num_inputs - 1)
        samples = np.arange(self.num_samples)
        # signals[k[n], :, n] for every n, as C x L
        return signals[k, :, samples].T.copy()

    def generate_inputs(self, special_values=False, min_val=-10.0, max_val=10.0):
        """SDK test signals: N random C x L arrays (for gen_data.py only).

        float32 / float64: uniform in [min_val, max_val]; with special_values, NaN, +-Inf, -0.0 and a denormal of the
        type are written into every signal at different samples.
        """
        shape = (self.num_channels, self.num_samples)
        signals = []
        for i in range(self.num_inputs):
            x = np.random.uniform(low=min_val, high=max_val, size=shape).astype(self.in_dtype)
            if special_values:
                denormal = 1e-40 if self.in_dtype == np.float32 else 1e-310
                specials = [np.nan, np.inf, -np.inf, -0.0, denormal]
                for j, v in enumerate(specials):
                    x[j % self.num_channels, (i + 2 * j) % self.num_samples] = v
            signals.append(x)
        return signals

    def generate_ctrl(self, pattern, frame=0):
        """SDK control row (1 x L, int32) for one frame (for gen_data.py only).

        random    : uniform in [-2, N + 1], so some values lie outside 0 .. N - 1 on both sides
        every     : 0, 1, .., N - 1, 0, 1, ..: a new signal on every sample, starting at frame % N
        constant  : frame % N for the whole frame
        extremes  : random in 0 .. N - 1 with INT32_MIN, -1, N and INT32_MAX written at fixed samples
        """
        n = self.num_samples
        if pattern == "random":
            ctrl = np.random.randint(-2, self.num_inputs + 2, size=n)
        elif pattern == "every":
            ctrl = (np.arange(n) + frame) % self.num_inputs
        elif pattern == "constant":
            ctrl = np.full(n, frame % self.num_inputs)
        elif pattern == "extremes":
            ctrl = np.random.randint(0, self.num_inputs, size=n).astype(np.int64)
            for pos, v in zip([0, n // 3, n // 2, n - 1], [INT32_MIN, -1, self.num_inputs, INT32_MAX]):
                ctrl[pos] = v
        else:
            raise ValueError(f"unknown control pattern {pattern}")
        return ctrl.astype(np.int32).reshape(1, n)
