# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np



class ConditionalReplace:
    """Reference model of the conditionalReplace kernel (per-channel compare against a constant, replace on hit)."""

    def __init__(self, *, num_channels=None, in_dtype=None, pCompareType=None, pConstValue=None,
                 pReplaceValue=None, dType=None, numChannels=None, testId=0, **_):
                 
        self.numChannels = int(num_channels if num_channels is not None else numChannels)
        self.npType = str(in_dtype) if in_dtype is not None else dType[:-2]
        if pCompareType is None:
            pCompareType = (np.arange(self.numChannels) + int(testId)) % 6
        self.compareType = np.asarray(pCompareType).astype(self.npType).reshape(-1)
        if pConstValue is not None:
            self.constValue = np.asarray(pConstValue).astype(self.npType).reshape(-1)
        if pReplaceValue is not None:
            self.replaceValue = np.asarray(pReplaceValue).astype(self.npType).reshape(-1)

    def generate_inputs(self, shape):
        """Generate the input of the given 2D shape plus the per-channel parameters (test-data only).

        Returns (in0, in1) where in1 = concat(compareType, constValue, replaceValue), one entry per channel each.
        """
        npType = self.npType
        # [-5, 5]: small enough that samples often equal the constants, so == and != see both outcomes
        in0 = np.random.randint(low=-5, high=6, size=shape).astype(npType)
        self.constValue = np.random.randint(low=-3, high=4, size=self.numChannels).astype(npType)
        self.replaceValue = np.random.randint(low=-100, high=101, size=self.numChannels).astype(npType)
        in1 = np.concatenate([self.compareType, self.constValue, self.replaceValue])
        return in0, in1

    def exec(self, x):
        """Replace x with replaceValue[ch] where the compare against constValue[ch] hits; row r belongs to channel r % numChannels."""
        out = np.zeros_like(x)
        for row in range(x.shape[0]):
            ch = row % self.numChannels
            xr = x[row]
            c = self.constValue[ch]
            hit = [xr == c, xr != c, xr < c, xr <= c, xr > c, xr >= c][int(self.compareType[ch])]
            out[row] = np.where(hit, self.replaceValue[ch], xr)
        return out
