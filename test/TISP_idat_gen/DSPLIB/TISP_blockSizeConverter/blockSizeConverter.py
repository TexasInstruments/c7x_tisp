# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class BlockSizeConverter:
    """Reference model of the blockSizeConverter kernel: every output channel is the last outSamples samples of the
    channel's stream, the overlap kept from the earlier exec calls followed by the new input. The overlap starts at 0
    and carries from one exec call to the next."""

    def __init__(self, *, dType, numChannels, inSamples, outBlockSize, isInterleave, **_):
        self.dType = dType
        self.numChannels = numChannels
        self.inSamples = inSamples
        self.outSamples = self.out_samples(outBlockSize, inSamples)
        self.isInterleave = isInterleave
        self.init()

    @staticmethod
    def out_samples(outBlockSize, inSamples):
        """Output samples per channel: outBlockSize itself, or k * inSamples when it is -k."""
        outSamples = outBlockSize if outBlockSize > 0 else -outBlockSize * inSamples
        if outSamples < inSamples or outSamples == 0:
            raise ValueError("outBlockSize %d is not valid for %d input samples" % (outBlockSize, inSamples))
        return outSamples

    def init(self):
        """Resolve the numpy type and zero the overlap (called by the constructor, and to restart the stream)."""
        d = self.dType
        self.isFloat = d[0] == "f" or d[0] == "d"
        self.npType = ("float32" if d[0] == "f" else "float64") if self.isFloat else d[:-2]
        self.state = np.zeros((self.numChannels, self.outSamples - self.inSamples), dtype=self.npType)

    def generate_inputs(self):
        """Generate one frame of input [numChannels, inSamples] (test-data only)."""
        shape = (self.numChannels, self.inSamples)
        if self.isFloat:
            return np.random.uniform(low=-10, high=10, size=shape).astype(self.npType)
        # Full range of the type, so a sample moved with the wrong width cannot match
        info = np.iinfo(self.npType)
        rng = np.random.default_rng(np.random.randint(1 << 31))
        return rng.integers(info.min, info.max, size=shape, dtype=self.npType, endpoint=True)

    def exec(self, in0):
        """One frame in the node's layout (interleaved: [samples, channels], else [channels, samples]); same as the
        DSPLIB golden model, with the overlap kept in self.state."""
        if self.isInterleave == 1:
            in0 = in0.T
        out = np.concatenate((self.state, in0), axis=1)
        self.state = out[:, self.inSamples :].copy()
        return out.T.copy() if self.isInterleave == 1 else out
