# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class AsymmetricLimiter:
    """Reference model of the asymmetricLimiter kernel (limit to [lower, upper]).

    ``exec`` is element-wise, so it processes each frame of any shape and
    any number of concatenated frames at once.
    """

    def __init__(self, *, in_dtype, lower, upper, **_):
        self.dtype = np.dtype(in_dtype)
        # the kernel holds the bounds as single-precision floats, also for double data
        self.lower = np.float32(lower).astype(self.dtype)
        self.upper = np.float32(upper).astype(self.dtype)

    def exec(self, x):
        """Limit ``x`` to ``[lower, upper]``; when lower > upper every sample becomes upper."""
        # the lower bound is applied first, then the upper one, as in the kernel
        return np.minimum(np.maximum(x, self.lower), self.upper)

    @classmethod
    def generate_inputs(
        cls,
        *,
        num_samples,
        num_channels,
        in_dtype,
        num_blocks=1,
        min_val=-10.0,
        max_val=10.0,
        **_,
    ):
        """SDK test signal (for gen_data.py only).

        Returns:
            x with shape (channels * num_blocks, samples).
        """
        dtype = np.dtype(in_dtype)
        x = np.random.uniform(
            low=min_val, high=max_val, size=(num_channels * num_blocks, num_samples)
        ).astype(dtype)
        return x
