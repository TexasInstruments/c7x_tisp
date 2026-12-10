# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class SampleAndHold:
    """Reference model of the sampleAndHold kernel: a nonzero trigger takes the input sample as the new held value
    of its channel, and every output sample is the held value. A trigger dimension of 1 broadcasts over channels or
    samples. The held values start at 0 and carry from one exec call to the next."""

    # Default trigger type per data type; a test case can name the other signedness, which the kernel also takes
    TRIG_TYPE = {
        "int8_t": "int8",
        "uint8_t": "uint8",
        "int16_t": "int16",
        "uint16_t": "uint16",
        "int32_t": "int32",
        "uint32_t": "uint32",
        "int64_t": "int64",
        "uint64_t": "uint64",
        "float": "int32",
        "double": "int64",
    }

    def __init__(self, *, dType, numChannels, isInterleave, trigType=None, **_):
        self.dType = dType
        self.trigType = trigType
        self.numChannels = numChannels
        self.isInterleave = isInterleave
        self.init()

    def init(self):
        """Resolve the input and trigger numpy types and zero the held values (called by the constructor)."""
        d = self.dType
        self.isFloat = d[0] == "f" or d[0] == "d"
        self.npType = ("float32" if d[0] == "f" else "float64") if self.isFloat else d[:-2]
        self.trigNpType = self.TRIG_TYPE[d] if self.trigType is None else self.trigType[:-2]
        if np.dtype(self.trigNpType).kind not in "iu" or np.dtype(self.trigNpType).itemsize != np.dtype(self.npType).itemsize:
            raise ValueError("trigType '%s' is not an integer of the dType '%s' width" % (self.trigType, d))
        self.state = np.zeros(self.numChannels, dtype=self.npType)

    def generate_inputs(self, shape, trigShape):
        """Generate one frame of input [numChannels, numSamples] and trigger [trigChannels, trigSamples]
        (test-data only)."""
        npType = self.npType
        if self.isFloat:
            [minVal, maxVal] = [-10, 10]
            in0 = np.random.uniform(low=minVal, high=maxVal, size=shape).astype(npType)
        else:
            # Full range for 8-bit types, [-1000, 1000] clipped to the type otherwise
            [minVal, maxVal] = [max(np.iinfo(npType).min, -1000), min(np.iinfo(npType).max, 1000)]
            in0 = np.random.randint(low=minVal, high=maxVal + 1, size=shape).astype(npType)

        # The trigger is mostly 0; an unsigned trigger has no -1, so its largest value takes that place
        big = -1 if self.trigNpType[0] == "i" else np.iinfo(self.trigNpType).max
        trig = np.random.choice(np.array([0, 0, 0, 0, 0, 1, big, 7], dtype=self.trigNpType), size=trigShape)
        return in0, trig

    def exec(self, in0, trig):
        """One frame in the node's layout (interleaved: [samples, channels], else [channels, samples]); same as the
        DSPLIB golden model, with the held values kept in self.state."""
        if self.isInterleave == 1:
            in0 = in0.T
            trig = trig.T
        numChannels, numSamples = in0.shape
        trigChannels, trigSamples = trig.shape
        if trigChannels not in (1, numChannels) or trigSamples not in (1, numSamples):
            raise ValueError("trigger shape %s does not match input shape %s" % (trig.shape, in0.shape))

        out = np.empty_like(in0)
        for c in range(numChannels):
            tc = 0 if trigChannels == 1 else c
            for n in range(numSamples):
                tn = 0 if trigSamples == 1 else n
                if trig[tc, tn] != 0:
                    self.state[c] = in0[c, n]
                out[c, n] = self.state[c]

        return out.T.copy() if self.isInterleave == 1 else out
