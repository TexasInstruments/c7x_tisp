# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import math

import numpy as np


# SDK C type names (as used in the test-case CSV files) -> numpy dtype names
_C_TO_NP_DTYPE = {"float": "float32", "double": "float64"}


class Delay:
    """Reference model of the delay kernel (same sample delay on every channel).

    One exec() call processes one frame, in the kernel's layout: [num_samples, num_channels]
    when is_interleaved, else [num_channels, num_samples]. The delay line is kept in the object.

    delayMode 0 runs delay as given, delaySize in samples; delayMode 1 is blockDelay, which calls delay with
    delaySize * numSamples, in the given mode (0 linear, 1 circular); delayMode 2 takes the delay from
    delayMs, converted to samples as floor(delayMs * samplingRate / 1000), like the node. delayMs is
    rounded to float32 first, as the node holds it, and the product is computed in double.

    The delay buffer is sized from the resulting delay in samples.
    """

    def __init__(
        self,
        *,
        num_channels,
        num_samples,
        in_dtype,
        is_interleaved,
        mode,
        delaySize,
        delayMode=0,
        delayMs=0.0,
        samplingRate=48000.0,
        **_,
    ):
        if delayMode not in (0, 1, 2):
            raise ValueError(f"Unsupported delayMode: {delayMode}")
        if mode not in (0, 1):
            raise ValueError(f"Unsupported mode: {mode}")
        self.delayMode = int(delayMode)
        self.dType = np.dtype(in_dtype)
        self.interleave = int(bool(is_interleaved))
        self.numChannels = int(num_channels)
        self.numSamples = int(num_samples)
        self.mode = int(mode)
        if self.delayMode == 1:
            self.delaySize = int(delaySize) * self.numSamples
        elif self.delayMode == 2:
            self.delaySize = self.ms_to_samples(delayMs, samplingRate)
        else:
            self.delaySize = int(delaySize)
        self.init()

    @staticmethod
    def ms_to_samples(delayMs, samplingRate):
        """Delay in samples for a delay in ms, as the node computes it (float32 inputs, double math, floor)."""
        ms = float(np.float32(delayMs))
        rate = float(np.float32(samplingRate))
        if not (math.isfinite(ms) and ms >= 0.0):
            raise ValueError("delayMs must be finite and non-negative")
        if not (math.isfinite(rate) and 1.0 <= rate <= 192000.0):
            raise ValueError("samplingRate is out of range")
        samples = int(math.floor((ms * rate) / 1000.0))
        if samples > 0xFFFFFFFF:
            raise ValueError("delayMs in samples is too large")
        return samples

    @staticmethod
    def generate_inputs(dType, interleave, numChannels, numSamples, numBlocks):
        """SDK test signal: random input for numBlocks frames, in the kernel's layout,
        [numBlocks * numSamples, numChannels] when interleaved, else
        [numChannels, numBlocks * numSamples].

        Only gen_data.py calls this. Draws from np.random.
        """
        npType = _C_TO_NP_DTYPE.get(dType, dType)
        if npType not in ("float32", "float64"):
            raise ValueError(f"Unsupported data type: {dType}")
        # range of the 32-bit signed integer type, as in the SDK test
        minVal = -(2 ** 31)
        maxVal = 2 ** 31

        if interleave == 1:
            return np.random.uniform(
                low=minVal, high=maxVal, size=(numBlocks * numSamples, numChannels)
            ).astype(npType)
        return np.random.randint(
            low=minVal, high=maxVal, size=(numChannels, numBlocks * numSamples)
        ).astype(npType)

    def init(self):
        """Create the persistent state (delay buffer and indices) for the kernel."""
        numSamples = self.numSamples
        delaySize = self.delaySize

        if self.mode == 0:
            delayBuffSize = numSamples + delaySize
        elif (numSamples + delaySize) < 512:
            delayBuffSize = 512
        else:
            delayBuffSize = 2 ** int(np.ceil(np.log2(numSamples + delaySize)))

        self.delayBuffSize = delayBuffSize
        self.delayBuff = np.zeros((self.numChannels, delayBuffSize), dtype=self.dType)
        self.readIdx = 0
        self.writeIdx = delaySize

    def reset(self):
        """Return to the initial (zero) state."""
        self.init()

    def exec(self, in_frame):
        """Process one frame; updates the delay line in the object.

        Args:
            in_frame: [num_samples, num_channels] if interleaved, else [num_channels, num_samples].

        Returns:
            out frame in the same layout as in_frame.
        """
        if self.interleave:
            return self._exec_planar(np.asarray(in_frame).T).T
        return self._exec_planar(np.asarray(in_frame))

    def _exec_planar(self, in_frame):
        """Process one planar frame (numChannels, numSamples)."""
        numChannels = self.numChannels
        numSamples = self.numSamples
        delaySize = self.delaySize
        delayBuff = self.delayBuff
        delayBuffSize = self.delayBuffSize

        out_frame = np.zeros((numChannels, numSamples), dtype=in_frame.dtype)

        if self.mode == 0:
            if delaySize < numSamples:
                out_frame[:, :delaySize] = delayBuff[:, :delaySize]
                out_frame[:, delaySize:] = in_frame[:, : numSamples - delaySize]
                if delaySize > 0:
                    delayBuff[:, :delaySize] = in_frame[:, numSamples - delaySize :]
            else:
                out_frame[:, :] = delayBuff[:, :numSamples]
                delayBuff[:, : delaySize - numSamples] = delayBuff[:, numSamples:delaySize]
                delayBuff[:, delaySize - numSamples : delaySize] = in_frame
        else:
            writeIdx = self.writeIdx
            readIdx = self.readIdx

            # Write Delay Buffer
            writeSampleCnt1 = min((delayBuffSize - writeIdx), numSamples)
            writeSampleCnt2 = numSamples - writeSampleCnt1
            delayBuff[:, writeIdx : writeIdx + writeSampleCnt1] = in_frame[:, :writeSampleCnt1]
            if (writeIdx + numSamples) >= delayBuffSize:
                writeIdx = 0
            else:
                writeIdx = writeIdx + numSamples
            if writeSampleCnt2 > 0:
                delayBuff[:, :writeSampleCnt2] = in_frame[:, writeSampleCnt1:]
                writeIdx = writeSampleCnt2

            # Read Delay Buffer
            readSampleCnt1 = min((delayBuffSize - readIdx), numSamples)
            readSampleCnt2 = numSamples - readSampleCnt1
            out_frame[:, :readSampleCnt1] = delayBuff[:, readIdx : readIdx + readSampleCnt1]
            if (readIdx + numSamples) >= delayBuffSize:
                readIdx = 0
            else:
                readIdx = readIdx + numSamples
            if readSampleCnt2 > 0:
                out_frame[:, readSampleCnt1:] = delayBuff[:, :readSampleCnt2]
                readIdx = readSampleCnt2

            self.writeIdx = writeIdx
            self.readIdx = readIdx

        return out_frame
