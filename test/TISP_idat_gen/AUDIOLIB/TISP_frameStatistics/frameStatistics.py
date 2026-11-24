# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class FrameStatistics:
    """Reference model of the frameStatistics kernel (one statistic across the channels at every sample time).

    One ``exec`` call takes one planar frame [num_channels, num_samples] and returns one row of num_samples values.
    statisticsType: 0 max, 1 min, 2 maxAbs, 3 minAbs, 4 mean, 5 rms, 6 stdDev, 7 variance, 8 avgEnergy, 9 sum,
    10 sumSquares. The maximum and minimum statistics use strict compares in channel order, so ties keep the lowest
    channel and NaN is ignored. As in the natural C of AUDIOLIB_frameStatistics, sums are taken in float64 with a
    two-pass population variance, then the result is cast to the sample data type.
    """

    MAX = 0
    MIN = 1
    MAX_ABS = 2
    MIN_ABS = 3
    MEAN = 4
    RMS = 5
    STDDEV = 6
    VARIANCE = 7
    AVG_ENERGY = 8
    SUM = 9
    SUM_SQUARES = 10

    def __init__(self, *, num_samples, num_channels, in_dtype, statisticsType):
        """
        Args:
            num_samples (int): Samples per channel per frame.
            num_channels (int): Number of channels.
            in_dtype: Sample dtype, "float32"/"float64" (or "float"/"double").
            statisticsType (int): Statistic, 0 to 10.
        """
        if int(statisticsType) not in range(11):
            raise ValueError(f"statisticsType must be 0 to 10, got {statisticsType!r}")
        self.num_samples = int(num_samples)
        self.num_channels = int(num_channels)
        self.dtype = np.dtype({"float": "float32", "double": "float64"}.get(in_dtype, in_dtype))
        self.statisticsType = int(statisticsType)

    def exec(self, x):
        """x: one frame [num_channels, num_samples]; returns the statistic of every sample time [num_samples]."""
        out, _ = self.exec_with_index(x)
        return out

    def exec_with_index(self, x):
        """x: one frame [num_channels, num_samples]; returns (out [num_samples] of the sample dtype, index
        [num_samples] of int32): index is the channel of the maximum or minimum (the lowest on ties), else 0."""
        dType = self.dtype.type
        src = np.asarray(x).astype(dType).reshape(self.num_channels, self.num_samples)
        statisticsType = self.statisticsType
        index = np.zeros(self.num_samples, dtype=np.int32)

        if statisticsType in (self.MAX, self.MIN, self.MAX_ABS, self.MIN_ABS):
            values = np.abs(src) if statisticsType in (self.MAX_ABS, self.MIN_ABS) else src
            isMax = statisticsType in (self.MAX, self.MAX_ABS)
            if statisticsType == self.MAX:
                start = -np.inf
            elif statisticsType == self.MAX_ABS:
                start = 0.0
            else:
                start = np.inf
            best = np.full(self.num_samples, start, dtype=dType)
            for ch in range(self.num_channels):
                with np.errstate(invalid="ignore"):
                    better = (values[ch] > best) if isMax else (values[ch] < best)
                best = np.where(better, values[ch], best)
                index = np.where(better, ch, index).astype(np.int32)
            out = best.astype(np.float64)
        else:
            x64 = src.astype(np.float64)
            sumValues = np.sum(x64, axis=0)
            sumSquares = np.sum(x64 * x64, axis=0)
            mean = sumValues / self.num_channels
            variance = np.sum((x64 - mean) ** 2, axis=0) / self.num_channels
            out = {
                self.MEAN: mean,
                self.RMS: np.sqrt(sumSquares / self.num_channels),
                self.STDDEV: np.sqrt(variance),
                self.VARIANCE: variance,
                self.AVG_ENERGY: sumSquares / self.num_channels,
                self.SUM: sumValues,
                self.SUM_SQUARES: sumSquares,
            }[statisticsType]

        return out.astype(dType), index

    def generate_inputs(self, *, shape, min_val=-10, max_val=10):
        """Uniform test data of the given shape, in the sample data type."""
        return np.random.uniform(low=min_val, high=max_val, size=shape).astype(self.dtype)
