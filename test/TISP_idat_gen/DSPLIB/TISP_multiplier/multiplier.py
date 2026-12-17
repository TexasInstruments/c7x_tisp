# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np

# C type name (as used in test_cases_list.csv) -> numpy type
NP_DTYPES = {
    "float": np.float32,
    "double": np.float64,
}


class Multiplier:
    """Reference model of the multiplier kernel.

    - oneChannelOutput = 1: product of every channel of every input, one output channel
    - oneChannelOutput = 0, two inputs, first input mono (AGC): out[c] = in0[0] * in1[c]
    - oneChannelOutput = 0 otherwise: channel-wise product, out[c] = prod_i in_i[c]

    The AGC rule is an assumption, see the kernel header. Products are accumulated in float64.
    """

    def __init__(self, *, dType, inChannels, inSamples, isInterleave, oneChannelOutput, **_):
        self.dType = dType
        self.inChannels = list(inChannels)
        self.inSamples = inSamples
        self.isInterleave = bool(isInterleave)
        self.oneChannelOutput = bool(oneChannelOutput)
        self.init()

    def init(self):
        """Resolve the numpy type, check the channel counts and compute the output channels."""
        if self.dType not in NP_DTYPES:
            raise ValueError(f"Unsupported dType '{self.dType}', expected one of {list(NP_DTYPES)}")
        self.npType = NP_DTYPES[self.dType]

        if len(self.inChannels) < 1 or any(c < 1 for c in self.inChannels):
            raise ValueError(f"numInputs and every channel count must be >= 1: {self.inChannels}")

        self.agc = (not self.oneChannelOutput) and len(self.inChannels) == 2 and self.inChannels[0] == 1
        if not self.oneChannelOutput and not self.agc and len(set(self.inChannels)) != 1:
            raise ValueError(
                f"oneChannelOutput=0 needs the same channel count for all inputs, got {self.inChannels}"
            )

        if self.oneChannelOutput:
            self.outChannels = 1
        elif self.agc:
            self.outChannels = self.inChannels[1]
        else:
            self.outChannels = self.inChannels[0]

        # products grow with the number of factors, so keep the range small
        self.minVal, self.maxVal = -2.0, 2.0

    def generate_inputs(self, seed=None):
        """Random input buffers in the storage layout of the kernel (test-data only)."""
        if seed is not None:
            np.random.seed(seed)
        inputs = []
        for ch in self.inChannels:
            shape = (self.inSamples, ch) if self.isInterleave else (ch, self.inSamples)
            inputs.append(np.random.uniform(self.minVal, self.maxVal, size=shape).astype(self.npType))
        return inputs

    def exec(self, *inputs):
        """Multiply the input buffers (a list or separate arrays); the output has the storage layout of the inputs."""
        if len(inputs) == 1 and isinstance(inputs[0], (list, tuple)):
            inputs = inputs[0]
        planar = [(x.T if self.isInterleave else x).astype(np.float64) for x in inputs]

        if self.oneChannelOutput:
            out = np.ones((1, self.inSamples), dtype=np.float64)
            for p in planar:
                out[0] *= np.prod(p, axis=0)
        elif self.agc:
            out = planar[0][0][np.newaxis, :] * planar[1]
        else:
            out = planar[0].copy()
            for p in planar[1:]:
                out *= p

        out = out.astype(self.npType)
        return out.T.copy() if self.isInterleave else out
