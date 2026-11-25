# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class SubBlockStatistics:
    """Reference model of the subBlockStatistics kernel: one statistic per sub-block of every block, per channel or
    over all channels.

    In stream mode (stream_mode = 1, sub_block_size equal to the block width) the statistic runs over every block
    executed since construction: the samples are carried across the blocks (exec calls) and computed in float64.
    """

    def __init__(
        self,
        *,
        sub_block_size,
        num_channels,
        flag_per_chan_stats,
        statistics_type,
        stream_mode=0,
        in_dtype="float32",
        **_,
    ):
        self.sub_block_size = int(sub_block_size)
        self.num_channels = int(num_channels)
        self.flag_per_chan_stats = bool(flag_per_chan_stats)
        self.statistics_type = int(statistics_type)
        self.stream_mode = int(stream_mode)
        self.dtype = np.dtype(in_dtype)
        self.init()

    def init(self):
        # Stream mode: every block merged since construction, starting from no samples
        self.history = []

    def generate_inputs(self, *, shape, min_val=-1.0, max_val=1.0):
        """Uniform test data of the given shape, in the sample data type."""
        return np.random.uniform(low=min_val, high=max_val, size=shape).astype(
            self.dtype
        )

    def compute_statistic(self, data):
        """Statistic over a flat array (0=max, 1=min, 2=max_abs, 3=mean, 4=rms, 5=std, 6=variance,
        7=avg_energy, 8=sum, 9=sum_squares)."""
        if data.size == 0:
            return 0.0
        if self.statistics_type == 0:  # Maximum
            return np.max(data)
        elif self.statistics_type == 1:  # Minimum
            return np.min(data)
        elif self.statistics_type == 2:  # Maximum Absolute Value
            return np.max(np.abs(data))
        elif self.statistics_type == 3:  # Mean
            return np.mean(data)
        elif self.statistics_type == 4:  # RMS
            return np.sqrt(np.mean(data**2))
        elif self.statistics_type == 5:  # Standard Deviation
            return np.std(data)
        elif self.statistics_type == 6:  # Variance
            return np.var(data)
        elif self.statistics_type == 7:  # Average Energy
            return np.mean(data**2)
        elif self.statistics_type == 8:  # Sum
            return np.sum(data)
        elif self.statistics_type == 9:  # Sum of Squares
            return np.sum(data**2)
        else:
            raise ValueError(f"Invalid statistics_type: {self.statistics_type}")

    def exec(self, x):
        """x: one block [num_channels, num_samples]; returns the statistics of the block,
        [num_channels or 1, num_samples // sub_block_size], and in stream mode advances the history."""
        x = np.asarray(x)
        if self.stream_mode:
            self.history.append(x.astype(np.float64))
            samples = np.concatenate(self.history, axis=1)
            if self.flag_per_chan_stats:
                y = [[self.compute_statistic(samples[ch])] for ch in range(self.num_channels)]
            else:
                y = [[self.compute_statistic(samples.ravel())]]
        else:
            num_sub_blocks = x.shape[1] // self.sub_block_size
            blocks = [x[:, i * self.sub_block_size : (i + 1) * self.sub_block_size] for i in range(num_sub_blocks)]
            if self.flag_per_chan_stats:
                y = [[self.compute_statistic(blk[ch]) for blk in blocks] for ch in range(self.num_channels)]
            else:
                y = [[self.compute_statistic(blk.ravel()) for blk in blocks]]
        return np.array(y, dtype=np.float64).astype(self.dtype)
