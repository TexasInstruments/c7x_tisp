# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class NumericExceptionHandler:
    """Reference model of the numericExceptionHandler kernel.

    Every sample that is not zero or normal (subnormal, NaN, +Inf, -Inf) is
    replaced by one constant of the data type; the number of replaced samples
    is kept in one counter that accumulates over exec() calls until reset().
    """

    def __init__(self, *, in_dtype, replace_value, **_):
        self.dtype = np.dtype(in_dtype)
        self.replace_value = self.dtype.type(replace_value)
        # a non-finite constant would leave the exception in the output
        if not np.isfinite(self.replace_value):
            raise ValueError("replace_value must be finite")
        self.replaced_count = 0

    def reset(self):
        self.replaced_count = 0

    def exec(self, x):
        """Replace subnormal/NaN/Inf samples in ``x`` (any shape) and update the counter."""
        x = np.asarray(x, dtype=self.dtype)
        # keep zero and normal values only
        keep = (x == 0) | ((np.abs(x) >= np.finfo(self.dtype).tiny) & np.isfinite(x))
        self.replaced_count += int(np.count_nonzero(~keep))
        return np.where(keep, x, self.replace_value).astype(self.dtype)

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
        special_ratio=0.1,
        seed=None,
        **_,
    ):
        """SDK test signal (for gen_data.py only): uniform values with NaN, +Inf,
        -Inf, subnormals (both signs) and -0.0 injected at random positions, at
        least one of each kind (the first three kinds only if there are < 6 samples).

        Returns:
            x with shape (channels * num_blocks, samples).
        """
        dtype = np.dtype(in_dtype)
        rng = np.random.default_rng(seed)
        shape = (num_channels * num_blocks, num_samples)
        x = rng.uniform(low=min_val, high=max_val, size=shape).astype(dtype)

        total = x.size
        if total < 3:
            raise ValueError("need at least 3 samples to hold NaN, +Inf and -Inf")
        info = np.finfo(dtype)
        # smallest subnormal, largest subnormal (negated), -0.0: the last is kept, the subnormals are replaced
        specials = np.array(
            [np.nan, np.inf, -np.inf, np.nextafter(dtype.type(0), dtype.type(1)),
             -np.nextafter(info.tiny, dtype.type(0)), -0.0],
            dtype=dtype,
        )
        n_kinds = len(specials) if total >= len(specials) else 3
        n_special = min(total, max(n_kinds, int(total * special_ratio)))
        idx = rng.choice(total, size=n_special, replace=False)
        # cycling guarantees every kind is present
        x.reshape(-1)[idx] = specials[np.arange(n_special) % n_kinds]
        return x
