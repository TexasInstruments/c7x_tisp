# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import math

import numpy as np


class AUDIOLIB_gainNChSmoothing:
    """Per-channel smoothed gain with two fade shapes, selected by fadeType.

    The kernel API is modelled as set() (called whenever the user changes a gain) followed
    by exec() on every block. The per-channel target is gain[ch].

    fadeType "SYMMETRIC":
        fadeTime is the ramp duration in ms. The gain moves by a constant ratio per sample
        (a straight line in dB), so fades up and down take the same time. Each sample is
        scaled by the current gain before it is multiplied by the step, and after
        N = int(fadeTime * fs / 1000) samples the gain snaps to the target exactly.

    fadeType "SMOOTH":
        fadeTime is the one-pole time constant in ms. Each sample first updates
        gain = target + decay, then scales the sample, then decay *= coeff, with
        coeff = exp(-1 / (fs * T)) and decay starting at (gain - target) * coeff. set() works
        out how many samples the slowest channel needs to come within
        GAIN_ATOL + GAIN_RTOL * |target| of its target and counts it down one frame per exec().
        When the count reaches 0 every channel is set to its target.

    fadeTime = 0 applies the target from the first sample in both modes.

    Unlike the AUDIOLIB model, fadeTime and fadeType can change on every set(), as the node's
    setParams does, so set() follows AUDIOLIB_gainNChSmoothing_set(): a SMOOTH set() drops any
    SYMMETRIC ramp in progress, and a SYMMETRIC set() also restarts the ramp of a channel that is
    not on its target yet (e.g. after a switch from SMOOTH mid-fade).
    """

    FADE_TYPES = ("SYMMETRIC", "SMOOTH")
    # Linear gain 0 is treated as -200 dB in the SYMMETRIC ratio so the ramp has a finite step.
    GAIN_FLOOR = 1.0e-10
    GAIN_RTOL = 1.0e-6
    GAIN_ATOL = 1.0e-8
    INT32_MAX = 2147483647

    def __init__(self, dType="float", inChannels=1, inSamples=1, samplingRate=48000, fadeTime=0.0,
                 fadeType="SYMMETRIC", isInterleaved=0, numExecReps=1):
        """Initialize the AUDIOLIB_gainNChSmoothing class with private members.

        Args:
            dType (str): Data type, e.g., "float", "double"
            inChannels (int): Number of input channels
            inSamples (int): Number of samples per channel per frame
            samplingRate (float): Sampling rate in Hz
            fadeTime (float): SYMMETRIC: ramp duration in ms. SMOOTH: time constant in ms
            fadeType (str): "SYMMETRIC" or "SMOOTH"
            isInterleaved (int): Whether data is interleaved (1) or planar (0)
            numExecReps (int): Number of frames processed
        """
        self._dType = dType.lower()
        self._npDtype = np.float64 if self._dType == "double" else np.float32
        self._samplingRate = float(samplingRate)
        self._numExecReps = int(numExecReps)

        self._inChannels = int(inChannels)
        self._inSamples = int(inSamples)
        self._isInterleaved = int(isInterleaved)

        dtype = self._npDtype
        # Internal state tracking per channel across frames; unity gain until set() is called
        self._currentGain = np.ones(self._inChannels, dtype=dtype)
        self._targetGain = np.ones(self._inChannels, dtype=dtype)
        self._gainStep = np.ones(self._inChannels, dtype=dtype)
        self._remainingFadeSamples = np.zeros(self._inChannels, dtype=np.int64)
        # Samples until every channel is on its target; 0 applies the targets directly.
        self._maxRemainingFadeSamples = 0
        self._setFade(fadeTime, fadeType)

    def _setFade(self, fadeTime, fadeType):
        """Derive the fade length and the SMOOTH coefficient from fadeTime, as set() does."""
        dtype = self._npDtype
        self._fadeTime = float(fadeTime)
        self._fadeType = fadeType.upper()
        if self._fadeType not in self.FADE_TYPES:
            raise ValueError(f"fadeType must be one of {self.FADE_TYPES}, got {fadeType}")

        # SYMMETRIC: fade length in samples, computed in the kernel's precision and truncated.
        self._totalFadeSamples = int((dtype(self._fadeTime) / dtype(1000.0)) * dtype(self._samplingRate))
        # SMOOTH: weight of the previous gain, exp(-1 / (fs * T)); 0 when fadeTime is 0.
        if self._fadeTime > 0.0:
            fs32 = float(np.float32(self._samplingRate))
            ft32 = float(np.float32(self._fadeTime))
            self._smoothingCoeff = dtype(np.exp(-1.0 / (fs32 * ft32 / 1000.0)))
        else:
            self._smoothingCoeff = dtype(0.0)

    def _smoothFadeSamples(self):
        """SMOOTH: samples until the slowest channel is within tolerance of its target.

        Returns:
            int: largest per-channel count, capped at INT32_MAX
        """
        dtype = self._npDtype
        coeff = float(self._smoothingCoeff)
        maxSamples = 0
        for ch in range(self._inChannels):
            target = dtype(self._targetGain[ch])
            tol = dtype(dtype(self.GAIN_ATOL) + dtype(dtype(self.GAIN_RTOL) * abs(target)))
            gap = abs(dtype(target - self._currentGain[ch]))
            if gap <= tol or coeff <= 0.0:
                n = 0
            elif coeff >= 1.0:
                n = self.INT32_MAX
            else:
                n = min(math.ceil(math.log(float(tol) / float(gap)) / math.log(coeff)), self.INT32_MAX)
            maxSamples = max(maxSamples, n)
        return maxSamples

    def _isClose(self, gain, reference):
        """True when gain is within GAIN_ATOL + GAIN_RTOL * |reference| of reference."""
        dtype = self._npDtype
        tol = dtype(dtype(self.GAIN_ATOL) + dtype(dtype(self.GAIN_RTOL) * abs(dtype(reference))))
        return abs(dtype(dtype(gain) - dtype(reference))) <= tol

    def set(self, initialGain, gain, fadeTime=None, fadeType=None):
        """Load new per-channel gains, as one set() call from a user interface would.

        Args:
            initialGain (array or None): Per-channel gain applied now; seeds the running gain
                                 with the channel at rest. None keeps the running gain, as
                                 every later set() from a user interface does.
            gain (array): Per-channel target gain
            fadeTime (float or None): New fade time in ms; None keeps the current one
            fadeType (str or None): New fade type; None keeps the current one
        """
        dtype = self._npDtype
        self._setFade(self._fadeTime if fadeTime is None else fadeTime,
                      self._fadeType if fadeType is None else fadeType)

        for ch in range(self._inChannels):
            if initialGain is not None:
                self._currentGain[ch] = dtype(initialGain[ch])
                self._targetGain[ch] = dtype(initialGain[ch])
                self._gainStep[ch] = dtype(1.0)
                self._remainingFadeSamples[ch] = 0
            target = dtype(gain[ch])

            if self._fadeType == "SMOOTH":
                self._targetGain[ch] = target
                self._gainStep[ch] = dtype(1.0)
                self._remainingFadeSamples[ch] = 0
                if self._smoothingCoeff == 0.0:
                    self._currentGain[ch] = target
                continue

            # Compare with the previous target, not the running gain: mid-fade the running
            # gain never equals the target, and a channel whose gains did not change must
            # keep its fade instead of restarting it with a full fadeTime.
            changed = not self._isClose(target, self._targetGain[ch])
            if not changed and self._remainingFadeSamples[ch] > 0:
                continue
            offTarget = not self._isClose(self._currentGain[ch], target)
            if (changed or offTarget) and self._totalFadeSamples > 0:
                floor = dtype(self.GAIN_FLOOR)
                start = max(dtype(self._currentGain[ch]), floor)
                ratio = dtype(max(target, floor) / start)
                self._currentGain[ch] = start
                # The kernel raises the float ratio to 1 / N in double precision
                self._gainStep[ch] = dtype(np.power(np.float64(ratio), 1.0 / np.float64(self._totalFadeSamples)))
                self._remainingFadeSamples[ch] = self._totalFadeSamples
            else:
                self._currentGain[ch] = target
                self._gainStep[ch] = dtype(1.0)
                self._remainingFadeSamples[ch] = 0
            self._targetGain[ch] = target

        if self._fadeType == "SMOOTH":
            self._maxRemainingFadeSamples = self._smoothFadeSamples()
        else:
            self._maxRemainingFadeSamples = int(np.max(self._remainingFadeSamples))
        if self._maxRemainingFadeSamples == 0:
            self._currentGain[:] = self._targetGain

    def _symmetricGain(self, ch, numSamples):
        """Gain curve for one frame of one channel, preserving fade progress (SYMMETRIC)."""
        dtype = self._npDtype
        gainCurve = np.empty(numSamples, dtype=dtype)
        gain = dtype(self._currentGain[ch])
        targetGain = dtype(self._targetGain[ch])
        gainStep = dtype(self._gainStep[ch])
        remaining = int(self._remainingFadeSamples[ch])

        for s in range(numSamples):
            if remaining > 0:
                gainCurve[s] = gain
                gain = dtype(gain * gainStep)
                remaining -= 1
                if remaining == 0:
                    gain = targetGain
            else:
                gainCurve[s] = targetGain
                gain = targetGain

        self._currentGain[ch] = gain
        self._remainingFadeSamples[ch] = remaining
        return gainCurve

    def _smoothGain(self, ch, numSamples):
        """Gain curve for one frame of one channel, preserving the smoother state (SMOOTH)."""
        dtype = self._npDtype
        gainCurve = np.empty(numSamples, dtype=dtype)
        gain = dtype(self._currentGain[ch])
        target = dtype(self._targetGain[ch])
        coeff = self._smoothingCoeff
        decay = dtype(dtype(gain - target) * coeff)

        for s in range(numSamples):
            gain = dtype(decay + target)
            gainCurve[s] = gain
            decay = dtype(decay * coeff)

        self._currentGain[ch] = gain
        return gainCurve

    def exec(self, in0):
        """Process frames of audio with the smoothed per-channel gains; one frame is one exec() call.

        Args:
            in0 (np.ndarray): [numFrames, numSamples, numChannels] when interleaved,
                              [numFrames, numChannels, numSamples] when planar

        Returns:
            (np.ndarray, np.ndarray): output in the input's layout, and the gain applied to
            every sample as [numFrames, numChannels, numSamples]
        """
        dtype = self._npDtype
        in0 = np.asarray(in0, dtype=dtype)
        out = np.empty_like(in0)

        if self._isInterleaved:
            numFrames, numSamples, numChannels = in0.shape
        else:
            numFrames, numChannels, numSamples = in0.shape
        gains = np.empty((numFrames, numChannels, numSamples), dtype=dtype)

        for frame in range(numFrames):
            converged = self._maxRemainingFadeSamples == 0
            for ch in range(numChannels):
                if converged:
                    gainCurve = np.full(numSamples, self._targetGain[ch], dtype=dtype)
                elif self._fadeType == "SMOOTH":
                    gainCurve = self._smoothGain(ch, numSamples)
                else:
                    gainCurve = self._symmetricGain(ch, numSamples)
                gains[frame, ch] = gainCurve

                if self._isInterleaved:
                    out[frame, :, ch] = in0[frame, :, ch] * gainCurve
                else:
                    out[frame, ch, :] = in0[frame, ch, :] * gainCurve

            # One frame of the fade done; at the end every channel is set exactly to its target
            if not converged:
                if self._maxRemainingFadeSamples > numSamples:
                    self._maxRemainingFadeSamples -= numSamples
                else:
                    self._maxRemainingFadeSamples = 0
                    self._currentGain[:] = self._targetGain

        return out, gains
