# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np

# C type name (as used in test_cases_list.csv) -> numpy type
NP_DTYPES = {
    "int8_t": np.int8,
    "uint8_t": np.uint8,
    "int16_t": np.int16,
    "uint16_t": np.uint16,
    "int32_t": np.int32,
    "uint32_t": np.uint32,
    "int64_t": np.int64,
    "uint64_t": np.uint64,
    "float": np.float32,
    "double": np.float64,
}


class Adder:
    """Reference model of the adder kernel.

    - oneChannelOutput = 0, oneValueOutput = 0: element-wise sum, every input has the same channel count
    - oneChannelOutput = 1: one output channel holding the sum over all channels of all inputs
    - oneValueOutput = 1: 1x1 output holding the sum of every element of every input

    Integers wrap around on overflow; floats are accumulated in float64.
    """

    def __init__(
        self, *, dType, inChannels, inSamples, isInterleave, oneChannelOutput, oneValueOutput, **_
    ):
        self.dType = dType
        self.inChannels = list(inChannels)
        self.inSamples = inSamples
        self.isInterleave = bool(isInterleave)
        self.oneChannelOutput = bool(oneChannelOutput)
        self.oneValueOutput = bool(oneValueOutput)
        self.init()

    def init(self):
        """Resolve the numpy type, check the channel counts and compute the value range (called by the constructor)."""
        if self.dType not in NP_DTYPES:
            raise ValueError(f"Unsupported dType '{self.dType}', expected one of {list(NP_DTYPES)}")
        self.npType = NP_DTYPES[self.dType]
        self.isFloat = np.issubdtype(self.npType, np.floating)

        if len(self.inChannels) < 1 or any(c < 1 for c in self.inChannels):
            raise ValueError(f"numInputs and every channel count must be >= 1: {self.inChannels}")
        if not self.oneChannelOutput and len(set(self.inChannels)) != 1:
            raise ValueError(
                f"oneChannelOutput=0 needs the same channel count for all inputs, got {self.inChannels}"
            )

        self.outChannels = 1 if (self.oneChannelOutput or self.oneValueOutput) else self.inChannels[0]

        if self.isFloat:
            self.minVal, self.maxVal = -10.0, 10.0
        else:
            # small enough that no sum overflows, so the reference does not depend on wrap-around
            count = sum(self.inChannels) * (self.inSamples if self.oneValueOutput else 1)
            bound = min(int(np.iinfo(self.npType).max) // count, 1000)
            if bound < 1:
                raise ValueError(f"Too many values ({count}) summed into one output for {self.dType}")
            self.minVal = 0 if np.issubdtype(self.npType, np.unsignedinteger) else -bound
            self.maxVal = bound

    def generate_inputs(self):
        """Random input buffers in the storage layout of the kernel (test-data only)."""
        inputs = []
        for ch in self.inChannels:
            shape = (self.inSamples, ch) if self.isInterleave else (ch, self.inSamples)
            if self.isFloat:
                inp = np.random.uniform(self.minVal, self.maxVal, size=shape)
            else:
                inp = np.random.randint(int(self.minVal), int(self.maxVal) + 1, size=shape)
            inputs.append(inp.astype(self.npType))
        return inputs

    def exec(self, *inputs):
        """Sum the input buffers (a list or separate arrays); the output has the storage layout of the inputs."""
        if len(inputs) == 1 and isinstance(inputs[0], (list, tuple)):
            inputs = inputs[0]
        accType = np.float64 if self.isFloat else self.npType
        planar = [p.T if self.isInterleave else p for p in inputs]

        if self.oneValueOutput:
            total = np.zeros((), dtype=accType)
            for p in planar:
                total += p.sum(dtype=accType)
            return np.array([[total]], dtype=accType).astype(self.npType)

        if self.oneChannelOutput:
            out = np.zeros((1, self.inSamples), dtype=accType)
            for p in planar:
                out += p.sum(axis=0, dtype=accType)[np.newaxis, :]
        else:
            out = np.zeros(planar[0].shape, dtype=accType)
            for p in planar:
                out += p.astype(accType)

        out = out.astype(self.npType)
        return out.T.copy() if self.isInterleave else out
