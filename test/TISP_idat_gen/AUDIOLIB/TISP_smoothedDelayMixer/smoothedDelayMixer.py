# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np

# Old delay's weight at or below which the smoothing ends (end of that frame); a float literal in C
FADE_DONE_THRESHOLD = np.float32(1.0e-5)

# SDK C type names (as used in the test-case CSV files) -> numpy dtype names
_C_TO_NP_DTYPE = {"float": "float32", "double": "float64"}


def _one_pole(timeMs, samplingRate):
    """Smoothing coefficient 1 - exp(-1 / (fs * T)); 0 ms gives 1, i.e. no smoothing.

    Time is float32 and rate is int32 in C.
    """
    timeMs = float(np.float32(timeMs))
    if timeMs > 0:
        return 1.0 - np.exp(-1.0 / (float(int(samplingRate)) * timeMs / 1000.0))
    return 1.0


class SmoothedDelayMixer:
    """Reference model of the smoothedDelayMixer kernel (N inputs mixed into M outputs).

    Path p = m * in_channels + i is input i feeding output m; every path has its own delay and gain:
        y_m[n] = sum_i gain[p][n] * x_i[n - delay[p]]

    One exec() call processes one frame, in the kernel's layout: [num_samples, channels] when
    is_interleaved, else [channels, num_samples]. The delay lines, the delay fade and the running
    gains are kept in the object. The model starts at pDelay / pGain; set_delay() and set_gain()
    change them, smoothed when the matching smoothing time is > 0.
    """

    def __init__(
        self,
        *,
        in_channels,
        out_channels,
        num_samples,
        in_dtype,
        is_interleaved,
        mode,
        maxDelay,
        pDelay,
        pGain,
        smoothingTimeDelay=0.0,
        smoothingTimeGain=0.0,
        samplingRate=48000,
        **_,
    ):
        if mode not in (0, 1):
            raise ValueError(f"Unsupported mode: {mode}")
        self.mode = int(mode)
        self.dType = np.dtype(_C_TO_NP_DTYPE.get(str(in_dtype), in_dtype))
        self.is_interleaved = bool(is_interleaved)
        self.inChannels = int(in_channels)
        self.outChannels = int(out_channels)
        self.numPaths = self.inChannels * self.outChannels
        self.numSamples = int(num_samples)
        self.maxDelay = int(maxDelay)
        self.initialDelay = self._check_delay(pDelay)
        self.initialGain = self._check_gain(pGain)

        self.coeffDelay = _one_pole(smoothingTimeDelay, samplingRate)
        self.coeffGain = _one_pole(smoothingTimeGain, samplingRate)
        self.smoothDelay = float(np.float32(smoothingTimeDelay)) > 0
        self.init()

    @staticmethod
    def generate_inputs(rng, dType, interleave, numChannels, numSamples, numBlocks):
        """SDK test signal: full-scale audio for numBlocks frames, in the kernel's layout.

        Full scale keeps the cross-fade error small against the tests' absolute tolerance.

        Args:
            rng: numpy Generator.
            dType: SDK C type name ("float" / "double") or numpy name.
            interleave: 1 for interleaved layout.
            numChannels: input channel count.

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

    def _check_delay(self, values):
        """One delay per path within 0..maxDelay, as signed ints: the circular read index is writeIdx - delay."""
        delay = np.asarray(values).astype(int).reshape(-1)
        if delay.size != self.numPaths:
            raise ValueError(f"expected {self.numPaths} delays, got {delay.size}")
        if np.any(delay > self.maxDelay) or np.any(delay < 0):
            raise ValueError("delay must be within 0..maxDelay")
        return delay

    def _check_gain(self, values):
        """One finite linear gain per path."""
        gain = np.asarray(values).reshape(-1)
        if gain.size != self.numPaths:
            raise ValueError(f"expected {self.numPaths} gains, got {gain.size}")
        if not np.all(np.isfinite(gain)):
            raise ValueError("gain must be finite")
        return gain

    def init(self):
        """Create the persistent state (delay buffer, write indices, delay fade, running gains) for the kernel."""
        dtype = self.dType.type
        numSamples = self.numSamples
        if self.mode == 0:
            delayBuffSize = numSamples + self.maxDelay
        elif (numSamples + self.maxDelay) < 512:
            delayBuffSize = 512
        else:
            delayBuffSize = 2 ** int(np.ceil(np.log2(numSamples + self.maxDelay)))

        self.delayBuffSize = delayBuffSize
        self.delayBuff = np.zeros((self.inChannels, delayBuffSize), dtype=self.dType)
        self.writeIdx = [0] * self.inChannels

        self.delay = self.initialDelay.copy()
        self.prevDelay = self.initialDelay.copy()
        self.fading = False
        self.oldWeight = dtype(0.0)
        self.oneMinusCoeffDelay = dtype(dtype(1.0) - dtype(self.coeffDelay))

        self.gain = np.array(self.initialGain, dtype=self.dType)
        self.oneMinusCoeffGain = dtype(dtype(1.0) - dtype(self.coeffGain))
        self._set_target_gain(self.initialGain)

    def reset(self):
        """Return to the initial (zero) state."""
        self.init()

    def set_delay(self, targetDelay):
        """Switch to new per-path delays; cross-fades from the current ones if smoothingTimeDelay > 0."""
        target = self._check_delay(targetDelay)
        self.prevDelay = self.delay.copy()
        self.delay = target
        if self.smoothDelay:
            self.fading = True
            self.oldWeight = self.dType.type(1.0)

    def set_gain(self, targetGain):
        """Move every path's gain to targetGain: one-pole if smoothingTimeGain > 0, else at once."""
        self._set_target_gain(self._check_gain(targetGain))

    def _set_target_gain(self, targetGain):
        dtype = self.dType.type
        target = np.array(targetGain, dtype=self.dType)
        self.targetTimesCoeffGain = (target * dtype(self.coeffGain)).astype(dtype)

    def exec(self, in_frame):
        """Process one frame; updates the delay lines, the delay fade and the gains in the object.

        Args:
            in_frame: [num_samples, in_channels] if interleaved, else [in_channels, num_samples].

        Returns:
            out frame, [num_samples, out_channels] if interleaved, else [out_channels, num_samples].
        """
        if self.is_interleaved:
            return self._exec_planar(np.asarray(in_frame).T).T
        return self._exec_planar(np.asarray(in_frame))

    def _exec_planar(self, in_frame):
        """Process one planar frame (inChannels, numSamples) into (outChannels, numSamples)."""
        dtype = self.dType.type
        N = self.numSamples
        maxDelay = self.maxDelay
        delayBuffSize = self.delayBuffSize
        ramp = np.arange(N)

        # Weight of the old delay for every sample of this frame: w = w * (1 - coeff)
        w = None
        if self.fading:
            w = np.empty(N, dtype=self.dType)
            for n in range(N):
                self.oldWeight = dtype(self.oldWeight * self.oneMinusCoeffDelay)
                w[n] = self.oldWeight

        # Gain of every path for every sample of this frame: g = g * (1 - coeff) + target * coeff
        g = np.empty((self.numPaths, N), dtype=self.dType)
        for n in range(N):
            self.gain = (self.gain * self.oneMinusCoeffGain).astype(dtype) + self.targetTimesCoeffGain
            g[:, n] = self.gain

        # tapOf[ch](d) is input ch delayed by d samples, read before this frame is stored (linear) or after (circular)
        tapOf = []
        for ch in range(self.inChannels):
            if self.mode == 0:
                # delayBuff[ch, 0:maxDelay] holds the last maxDelay input samples
                ext = np.concatenate((self.delayBuff[ch, :maxDelay], in_frame[ch]))
                tapOf.append(lambda d, ext=ext: ext[maxDelay - d : maxDelay - d + N])
                self.delayBuff[ch, :maxDelay] = ext[ext.size - maxDelay :]
            else:
                frameWriteIdx = self.writeIdx[ch]
                self.delayBuff[ch, (frameWriteIdx + ramp) % delayBuffSize] = in_frame[ch]
                self.writeIdx[ch] = (frameWriteIdx + N) % delayBuffSize
                tapOf.append(lambda d, ch=ch, fw=frameWriteIdx: self.delayBuff[ch, (fw - d + ramp) % delayBuffSize])

        # Two steps per path: 1) delay (steady tap, or old -> new cross-fade), 2) gain and add into the output
        out_frame = np.empty((self.outChannels, N), dtype=self.dType)
        for m in range(self.outChannels):
            acc = None
            for i in range(self.inChannels):
                p = m * self.inChannels + i
                sample = tapOf[i](int(self.delay[p]))
                if w is not None:
                    tapOld = tapOf[i](int(self.prevDelay[p]))
                    sample = (sample + (w * (tapOld - sample)).astype(dtype)).astype(dtype)
                product = (g[p] * sample).astype(dtype)
                acc = product if acc is None else (acc + product).astype(dtype)
            out_frame[m] = acc

        # Smoothing ends at the end of the frame in which the old weight died out
        if self.fading and self.oldWeight <= dtype(FADE_DONE_THRESHOLD):
            self.fading = False
            self.prevDelay = self.delay.copy()

        return out_frame
