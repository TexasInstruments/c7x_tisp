# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: Apache-2.0

import numpy as np

# C type names -> numpy dtype names
NP_DTYPE = {"float": "float32", "double": "float64"}


class GainNChTrimSmoothing:
    """Per-channel smoothed gain with two fade shapes, selected by fadeType.

    The kernel API is modelled as set() (called whenever the user changes a gain) followed
    by exec() on every block. The per-channel target is masterGain * trimGain[ch].

    fadeType "SYMMETRIC":
        fadeTime is the ramp duration in ms. The gain moves by a constant ratio per sample
        (a straight line in dB), so fades up and down take the same time. Each sample is
        scaled by the current gain before it is multiplied by the step, and after
        N = int(fadeTime * fs / 1000) samples the gain snaps to the target exactly.

    fadeType "SMOOTH":
        fadeTime is the one-pole time constant in ms. Each sample first updates
        gain = gain * k + target * (1 - k), with k = exp(-1 / (fs * T)), and then scales the
        sample. The kernel evaluates it as gain = target + decay, decay = decay * k (decay
        starting at (gain - target) * k), which the model follows. The gain approaches the
        target and never snaps.

    The kernel derives its coefficients and keeps its per-channel state in float32 for every data
    type (exp/pow evaluated in double and rounded to float32); the model does the same.

    fadeTime = 0 applies the target from the first sample in both modes.
    """

    FADE_TYPES = ("SYMMETRIC", "SMOOTH")
    # Linear gain 0 is treated as -200 dB in the SYMMETRIC ratio so the ramp has a finite step.
    GAIN_FLOOR = np.float32(1.0e-10)
    # "Gain unchanged" tolerance of the kernel's set(): |new - old| <= ATOL + RTOL * |old|, in float32.
    GAIN_ATOL = np.float32(1.0e-8)
    GAIN_RTOL = np.float32(1.0e-6)

    def __init__(self, *, num_samples, num_channels, in_dtype="float32", is_interleaved=0,
                 samplingRate=48000, fadeTime=0.0, fadeType="SYMMETRIC", pTrimGains=None,
                 masterGain=1.0, bypassMode=0, **_):
        """Initialize the model; pTrimGains, when given, is loaded with set() as the node's first gains.

        Args:
            num_samples (int): Number of samples per channel per frame
            num_channels (int): Number of input channels
            in_dtype (str): Data type, e.g., "float32", "float64" (or the C names "float", "double")
            is_interleaved (int): Whether data is interleaved (1) or planar (0)
            samplingRate (float): Sampling rate in Hz
            fadeTime (float): SYMMETRIC: ramp duration in ms. SMOOTH: time constant in ms
            fadeType (str or int): "SYMMETRIC"/"SMOOTH", or the enum value 0/1
            pTrimGains (array or None): Per-channel trim gains
            masterGain (float): Gain applied on top of every channel's trim gain
            bypassMode (int): 1 copies the input to the output
        """
        self._npDtype = np.dtype(NP_DTYPE.get(str(in_dtype), str(in_dtype))).type
        self._samplingRate = float(samplingRate)
        self._fadeTime = float(fadeTime)
        self._fadeType = fadeType.upper() if isinstance(fadeType, str) else self.FADE_TYPES[int(fadeType)]
        if self._fadeType not in self.FADE_TYPES:
            raise ValueError(f"fadeType must be one of {self.FADE_TYPES}, got {fadeType}")
        self._bypassMode = bool(bypassMode)

        self._inChannels = int(num_channels)
        self._inSamples = int(num_samples)
        self._isInterleaved = int(is_interleaved)
        self.init()
        if pTrimGains is not None:
            self.set(None, pTrimGains, masterGain)

    def init(self):
        """Reset the per-channel state and derive the fade coefficients from fadeTime."""
        f32 = np.float32
        # Per-channel state across frames. The kernel keeps its state in float32 for every data type.
        self._currentGain = np.ones(self._inChannels, dtype=f32)
        self._targetGain = np.ones(self._inChannels, dtype=f32)
        self._gainStep = np.ones(self._inChannels, dtype=f32)
        self._remainingFadeSamples = np.zeros(self._inChannels, dtype=np.int64)

        # Derived from fadeTime as the kernel's set() does, in float32 for every data type.
        # SYMMETRIC: fade length in samples, (fadeTime / 1000.0f) * samplingRate, truncated.
        self._totalFadeSamples = int((f32(self._fadeTime) / f32(1000.0)) * f32(self._samplingRate))
        # SMOOTH: weight of the previous gain, exp(-1 / (fs * tau)), evaluated in double and rounded
        # to float32 as the kernel does; fadeTime 0 gives 0, i.e. the target immediately.
        if self._fadeTime > 0.0:
            self._smoothingCoeff = f32(np.exp(-1.0 / (float(f32(self._samplingRate)) * float(f32(self._fadeTime)) / 1000.0)))
        else:
            self._smoothingCoeff = f32(0.0)

    def set(self, initialGain, trimGain, masterGain=1.0):
        """Load new per-channel gains, as one set() call from a user interface would.

        Args:
            initialGain (array or None): Per-channel gain applied now; seeds the running gain
                                 with the channel at rest. It already includes masterGain, so
                                 it is not multiplied by it again. None keeps the running gain,
                                 as every later set() from a user interface does.
            trimGain (array): Per-channel gain setting; the target is masterGain * trimGain[ch]
            masterGain (float): Gain applied on top of every channel's trimGain
        """
        f32 = np.float32
        for ch in range(self._inChannels):
            if initialGain is not None:
                self._currentGain[ch] = f32(initialGain[ch])
                self._targetGain[ch] = f32(initialGain[ch])
                self._gainStep[ch] = f32(1.0)
                self._remainingFadeSamples[ch] = 0
            target = f32(f32(masterGain) * f32(trimGain[ch]))

            if self._fadeType == "SMOOTH":
                self._targetGain[ch] = target
                self._gainStep[ch] = f32(1.0)
                self._remainingFadeSamples[ch] = 0
                continue

            # Compare with the previous target, not the running gain: mid-fade the running
            # gain never equals the target, and a channel whose gains did not change must
            # keep its fade instead of restarting it with a full fadeTime.
            prevTarget = f32(self._targetGain[ch])
            changed = not (abs(target - prevTarget) <= f32(self.GAIN_ATOL + self.GAIN_RTOL * abs(prevTarget)))
            if not changed and self._remainingFadeSamples[ch] > 0:
                continue
            # A channel at rest may still be off its target; fade it from where it is.
            curGain = f32(self._currentGain[ch])
            offTarget = not (abs(target - curGain) <= f32(self.GAIN_ATOL + self.GAIN_RTOL * abs(target)))
            if (changed or offTarget) and self._totalFadeSamples > 0:
                start = max(curGain, self.GAIN_FLOOR)
                ratio = f32(max(target, self.GAIN_FLOOR) / start)
                self._currentGain[ch] = start
                # The kernel evaluates the per-sample step as (float) pow((double) ratio, 1.0 / N).
                self._gainStep[ch] = f32(np.power(float(ratio), 1.0 / float(self._totalFadeSamples)))
                self._remainingFadeSamples[ch] = self._totalFadeSamples
            else:
                self._currentGain[ch] = target
                self._gainStep[ch] = f32(1.0)
                self._remainingFadeSamples[ch] = 0
            self._targetGain[ch] = target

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
        coeff = dtype(self._smoothingCoeff)
        targetGain = dtype(self._targetGain[ch])
        # gain[n] = target + (gain0 - target) * coeff^(n + 1): the distance to the target decays by
        # coeff per sample (the kernel's form). The gain is updated first, then applied.
        decay = dtype((gain - targetGain) * coeff)

        for s in range(numSamples):
            gain = dtype(decay + targetGain)
            gainCurve[s] = gain
            decay = dtype(decay * coeff)

        self._currentGain[ch] = np.float32(gain)
        return gainCurve

    def exec(self, in0):
        """Process one frame of audio with the smoothed per-channel gains; the fade carries over
        to the next exec() call.

        Args:
            in0 (np.ndarray): [numSamples, numChannels] when interleaved,
                              [numChannels, numSamples] when planar

        Returns:
            np.ndarray: the frame scaled by the gains, in the input's layout
        """
        # bypass copies the input to the output, leaving the gain unapplied
        if self._bypassMode:
            return np.array(in0, copy=True)

        dtype = self._npDtype
        in0 = np.asarray(in0, dtype=dtype)
        out = np.empty_like(in0)

        if self._isInterleaved:
            numSamples, numChannels = in0.shape
        else:
            numChannels, numSamples = in0.shape
        computeGain = self._smoothGain if self._fadeType == "SMOOTH" else self._symmetricGain

        for ch in range(numChannels):
            gainCurve = computeGain(ch, numSamples)
            if self._isInterleaved:
                out[:, ch] = in0[:, ch] * gainCurve
            else:
                out[ch, :] = in0[ch, :] * gainCurve

        return out
