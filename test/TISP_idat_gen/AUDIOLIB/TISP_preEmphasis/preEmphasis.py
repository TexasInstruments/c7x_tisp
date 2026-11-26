# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class PreEmphasis:
    """Reference model of the preEmphasis kernel: y[n] = x[n] - alpha * x[n-1], per channel along the samples.

    The filter memory starts from silence and is carried across the blocks (exec calls).
    """

    def __init__(self, *, alpha, num_channels, in_dtype="float32", is_interleaved=True, **_):
        self.is_interleaved = bool(is_interleaved)
        self.alpha = np.float32(alpha)
        self.num_channels = int(num_channels)
        self.dtype = np.dtype(in_dtype)
        self.init()

    def init(self):
        # Filter memory (one value per channel), starting from silence
        self.prev = np.zeros(self.num_channels, dtype=np.float32)

    def generate_inputs(self, *, shape, min_val=-10, max_val=10):
        """Uniform test data of the given shape, in the sample data type."""
        return np.random.uniform(low=min_val, high=max_val, size=shape).astype(
            self.dtype
        )

    def exec(self, x):
        """x: one block, [num_channels, num_samples], or [num_samples, num_channels] when
        is_interleaved; returns the filtered block in the same layout and advances the
        filter memory."""
        x = np.asarray(x)
        y = np.empty_like(x)
        num_samples = x.shape[0] if self.is_interleaved else x.shape[1]
        for n in range(num_samples):
            # one sample across all channels: a row when interleaved, a column when planar
            xn = x[n, :] if self.is_interleaved else x[:, n]
            if self.is_interleaved:
                y[n, :] = xn - self.alpha * self.prev
            else:
                y[:, n] = xn - self.alpha * self.prev
            self.prev = xn
        return y
