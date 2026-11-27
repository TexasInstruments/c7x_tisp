# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import math

import numpy as np


class PolarityInverterN:
    """Per-channel polarity inversion that switches smoothly between +1 and -1.

    Models the node on top of AUDIOLIB_gainNChSmoothing with fadeType SMOOTH: each channel's
    target gain is -1 when it is inverted and +1 otherwise, and the gain follows a one-pole
    smoother with time constant smoothingTime ms.

    Every sample first updates gain = target + decay, then scales the sample, then
    decay *= coeff, with coeff = exp(-1 / (fs * T)) and decay starting at (gain - target) * coeff.
    set() works out how many samples the slowest channel needs to come within
    GAIN_ATOL + GAIN_RTOL * |target| of its target and counts it down one frame per exec().
    When the count reaches 0 every channel is set to its target. smoothingTime = 0 applies the
    target from the first sample.
    """

    GAIN_RTOL = 1.0e-6
    GAIN_ATOL = 1.0e-8
    INT32_MAX = 2147483647

    def __init__(self, dType="float", inChannels=1, samplingRate=48000, smoothingTime=10.0, isInterleaved=0, pIsInverted=None):
        """Initialize the PolarityInverterN class with private members.

        Args:
            dType (str): Data type, e.g., "float"
            inChannels (int): Number of input channels
            samplingRate (float): Sampling rate in Hz
            smoothingTime (float): Time constant of the switch in ms
            isInterleaved (int): Whether data is interleaved (1) or planar (0)
            pIsInverted (array or None): Per-channel invert flags to load through set(); None leaves unity gain
        """
        self._dType = dType.lower()
        self._npDtype = np.float64 if self._dType == "double" else np.float32
        self._samplingRate = float(samplingRate)
        self._inChannels = int(inChannels)
        self._isInterleaved = int(isInterleaved)

        dtype = self._npDtype
        # The kernel starts at unity gain until set() is called
        self._currentGain = np.ones(self._inChannels, dtype=dtype)
        self._targetGain = np.ones(self._inChannels, dtype=dtype)
        # Samples until every channel is on its target; 0 applies the targets directly.
        self._maxRemainingFadeSamples = 0
        self._setSmoothingTime(smoothingTime)
        if pIsInverted is not None:
            self.set(pIsInverted)

    def _setSmoothingTime(self, smoothingTime):
        """Derive the one-pole coefficient exp(-1 / (fs * T)) as the kernel set() does; 0 when T is 0."""
        dtype = self._npDtype
        self._smoothingTime = float(smoothingTime)
        if self._smoothingTime > 0.0:
            fs32 = float(np.float32(self._samplingRate))
            st32 = float(np.float32(self._smoothingTime))
            self._smoothingCoeff = dtype(np.exp(-1.0 / (fs32 * st32 / 1000.0)))
        else:
            self._smoothingCoeff = dtype(0.0)

    def _smoothFadeSamples(self):
        """Samples until the slowest channel is within tolerance of its target, capped at INT32_MAX."""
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

    def set(self, isInverted, smoothingTime=None):
        """Load new per-channel invert flags, as one setParams() call does; the switch starts from the gain each
        channel has reached.

        Args:
            isInverted (array): Per-channel flag; 1 inverts the channel, 0 passes it unchanged
            smoothingTime (float or None): New time constant in ms; None keeps the current one
        """
        dtype = self._npDtype
        self._setSmoothingTime(self._smoothingTime if smoothingTime is None else smoothingTime)

        gains = np.where(np.asarray(isInverted) != 0, -1.0, 1.0).astype(dtype)
        self._targetGain[:] = gains
        if self._smoothingCoeff == 0.0:
            self._currentGain[:] = gains

        self._maxRemainingFadeSamples = self._smoothFadeSamples()
        if self._maxRemainingFadeSamples == 0:
            self._currentGain[:] = self._targetGain

    def _smoothGain(self, ch, numSamples):
        """Gain curve for one frame of one channel, preserving the smoother state."""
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
        """Process audio: a 2D frame returns the output frame, a 3D stack of frames returns (output, gains).

        Args:
            in0 (np.ndarray): one frame [numSamples, numChannels] when interleaved, [numChannels, numSamples]
                              when planar; or [numFrames, ...] of those

        Returns:
            np.ndarray for a 2D frame; for 3D, (output in the input's layout, the gain applied to
            every sample as [numFrames, numChannels, numSamples])
        """
        in0 = np.asarray(in0, dtype=self._npDtype)
        if in0.ndim == 2:
            return self._execFrames(in0[np.newaxis])[0][0]
        return self._execFrames(in0)

    def _execFrames(self, in0):
        """Run each frame of a 3D stack through the switch, keeping the smoother state between frames."""
        dtype = self._npDtype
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
                else:
                    gainCurve = self._smoothGain(ch, numSamples)
                gains[frame, ch] = gainCurve

                if self._isInterleaved:
                    out[frame, :, ch] = in0[frame, :, ch] * gainCurve
                else:
                    out[frame, ch, :] = in0[frame, ch, :] * gainCurve

            # One frame of the switch done; at the end every channel is set exactly to its target
            if not converged:
                if self._maxRemainingFadeSamples > numSamples:
                    self._maxRemainingFadeSamples -= numSamples
                else:
                    self._maxRemainingFadeSamples = 0
                    self._currentGain[:] = self._targetGain

        return out, gains
