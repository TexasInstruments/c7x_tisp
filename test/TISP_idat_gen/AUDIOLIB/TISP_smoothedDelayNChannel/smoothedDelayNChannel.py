# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np

# Old delay's weight at or below which the smoothing ends (end of that frame); a float literal in C
FADE_DONE_THRESHOLD = np.float32(1.0e-5)

# SDK C type names (as used in the test-case CSV files) -> numpy dtype names
_C_TO_NP_DTYPE = {"float": "float32", "double": "float64"}


class SmoothedDelayNChannel:
    """Reference model of the smoothedDelayNChannel kernel (per-channel delay with cross-fade).

    One exec() call processes one frame, in the kernel's layout: [num_samples, num_channels]
    when is_interleaved, else [num_channels, num_samples]. The delay line and the fade state
    are kept in the object. The model starts at pDelay; set_delay() changes it, cross-fading
    from the current delay when smoothingTime > 0.
    """

    def __init__(
        self,
        *,
        num_channels,
        num_samples,
        in_dtype,
        is_interleaved,
        mode,
        pDelay,
        maxDelay=None,
        maxDelaySamples=0,
        maxDelayMs=0.0,
        delayUnit=0,
        smoothingTime=0.0,
        samplingRate=48000,
        bypassMode=0,
        **_,
    ):
        if mode not in (0, 1):
            raise ValueError(f"Unsupported mode: {mode}")
        self.mode = int(mode)
        self.bypassMode = bool(bypassMode)
        self.dType = np.dtype(_C_TO_NP_DTYPE.get(str(in_dtype), in_dtype))
        self.interleave = int(bool(is_interleaved))
        self.numChannels = int(num_channels)
        self.numSamples = int(num_samples)
        # maxDelay (samples) is the direct form; the node form gives samples or ms by delayUnit, floored like the node
        if maxDelay is None:
            maxDelay = self._to_samples(maxDelayMs if delayUnit == 1 else maxDelaySamples, delayUnit, samplingRate)
        self.maxDelay = int(maxDelay)
        self.initialDelay = np.array(
            [self._to_samples(v, delayUnit, samplingRate) for v in np.asarray(pDelay).reshape(-1)], dtype=int)
        if self.initialDelay.size != self.numChannels:
            raise ValueError(f"expected {self.numChannels} delays, got {self.initialDelay.size}")
        if np.any(self.initialDelay > self.maxDelay) or np.any(self.initialDelay < 0):
            raise ValueError("pDelay must be within 0..maxDelay")

        # Smoothing coefficient 1 - exp(-1 / (fs * T)); time is float32, rate is int32 in C
        self.smoothingTime = float(np.float32(smoothingTime))
        if self.smoothingTime > 0:
            fs = float(int(samplingRate))
            self.coeff = 1.0 - np.exp(-1.0 / (fs * self.smoothingTime / 1000.0))
        else:
            self.coeff = 1.0
        self.init()

    @staticmethod
    def _to_samples(value, delayUnit, samplingRate):
        """ms is read as float32, then floor(ms * fs / 1000) in double; samples pass through."""
        if delayUnit == 1:
            return int(np.floor(float(np.float32(value)) * float(int(samplingRate)) / 1000.0))
        return int(value)

    @staticmethod
    def generate_inputs(rng, dType, interleave, numChannels, numSamples, numBlocks):
        """SDK test signal: full-scale audio for numBlocks frames, in the kernel's layout.

        Full scale keeps the cross-fade error small against the tests' absolute tolerance.

        Args:
            rng: numpy Generator.
            dType: SDK C type name ("float" / "double") or numpy name.
            interleave: 1 for interleaved layout.

        Returns:
            [numBlocks * numSamples, numChannels] when interleaved, else [numChannels, numBlocks * numSamples].
        """
        npType = _C_TO_NP_DTYPE.get(dType, dType)
        if npType not in ("float32", "float64"):
            raise ValueError(f"Unsupported data type: {dType}")
        if interleave == 1:
            shape = (numBlocks * numSamples, numChannels)
        else:
            shape = (numChannels, numBlocks * numSamples)
        return rng.uniform(low=-1.0, high=1.0, size=shape).astype(npType)

    def init(self):
        """Create the persistent state (delay buffer, write indices, fade) for the kernel."""
        numSamples = self.numSamples
        if self.mode == 0:
            delayBuffSize = numSamples + self.maxDelay
        elif (numSamples + self.maxDelay) < 512:
            delayBuffSize = 512
        else:
            delayBuffSize = 2 ** int(np.ceil(np.log2(numSamples + self.maxDelay)))

        self.delayBuffSize = delayBuffSize
        self.delayBuff = np.zeros((self.numChannels, delayBuffSize), dtype=self.dType)
        self.writeIdx = [0] * self.numChannels
        self.delay = self.initialDelay.copy()
        self.prevDelay = self.initialDelay.copy()
        self.fading = False
        self.oldWeight = self.dType.type(0.0)

    def reset(self):
        """Return to the initial (zero) state."""
        self.init()

    def set_delay(self, targetDelay):
        """Switch to a new per-channel delay; cross-fades from the current one if smoothingTime > 0."""
        target = np.asarray(targetDelay).astype(int).reshape(-1)
        if target.size != self.numChannels:
            raise ValueError(f"expected {self.numChannels} delays, got {target.size}")
        if np.any(target > self.maxDelay) or np.any(target < 0):
            raise ValueError("delay must be within 0..maxDelay")
        self.prevDelay = self.delay.copy()
        self.delay = target
        if self.smoothingTime > 0:
            self.fading = True
            self.oldWeight = self.dType.type(1.0)

    def exec(self, in_frame):
        """Process one frame; updates the delay line and the fade in the object.

        Args:
            in_frame: [num_samples, num_channels] if interleaved, else [num_channels, num_samples].

        Returns:
            out frame in the same layout as in_frame.
        """
        # bypass copies the input to the output and leaves the delay line and fade untouched
        if self.bypassMode:
            return np.array(in_frame, copy=True)
        if self.interleave:
            return self._exec_planar(np.asarray(in_frame).T).T
        return self._exec_planar(np.asarray(in_frame))

    def _exec_planar(self, in_frame):
        """Process one planar frame (numChannels, numSamples)."""
        dtype = self.dType.type
        N = self.numSamples
        maxDelay = self.maxDelay
        delayBuffSize = self.delayBuffSize
        ramp = np.arange(N)

        # Weight of the old delay for every sample of this frame: w = w * (1 - coeff)
        w = None
        if self.fading:
            oneMinusCoeff = dtype(dtype(1.0) - dtype(self.coeff))
            steps = np.full(N, oneMinusCoeff, dtype=self.dType)
            steps[0] = dtype(self.oldWeight * oneMinusCoeff)
            w = np.cumprod(steps, dtype=self.dType)
            self.oldWeight = w[-1]

        out_frame = np.zeros((self.numChannels, N), dtype=in_frame.dtype)
        for ch in range(self.numChannels):
            dNew = int(self.delay[ch])
            dOld = int(self.prevDelay[ch])
            if self.mode == 0:
                # delayBuff[ch, 0:maxDelay] holds the last maxDelay input samples
                ext = np.concatenate((self.delayBuff[ch, :maxDelay], in_frame[ch]))
                tapNew = ext[maxDelay - dNew + ramp]
                tapOld = ext[maxDelay - dOld + ramp]
                if maxDelay > 0:
                    self.delayBuff[ch, :maxDelay] = ext[-maxDelay:]
            else:
                # Write this frame into the ring, then read the taps behind where it was written
                frameWriteIdx = self.writeIdx[ch]
                self.delayBuff[ch, (frameWriteIdx + ramp) % delayBuffSize] = in_frame[ch]
                self.writeIdx[ch] = (frameWriteIdx + N) % delayBuffSize
                tapNew = self.delayBuff[ch, (frameWriteIdx - dNew + ramp) % delayBuffSize]
                tapOld = self.delayBuff[ch, (frameWriteIdx - dOld + ramp) % delayBuffSize]

            # Cross-fade old -> new while fading, else the delayed input
            if w is not None:
                out_frame[ch] = tapNew + w * (tapOld - tapNew)
            else:
                out_frame[ch] = tapNew

        # Smoothing ends at the end of the frame in which the old weight died out
        if self.fading and self.oldWeight <= dtype(FADE_DONE_THRESHOLD):
            self.fading = False
            self.prevDelay = self.delay.copy()

        return out_frame
