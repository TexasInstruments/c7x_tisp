# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np

# The kernel outputs 0 once the phase magnitude passes this limit (huge start phases)
MAX_PHASE = 1048576.0


class SinusoidGenerator:
    """Reference model of the sinusoidGenerator kernel (sine with a smoothed frequency glide).

    One ``exec`` call produces one frame of ``num_samples`` samples; the phase and the smoothed phase
    increment are carried from frame to frame. The scalar and vector kernels share this model.
    """

    def __init__(
        self,
        *,
        num_samples,
        in_dtype,
        startPhase,
        smoothingTime,
        samplingRate,
        startFrequency,
        targetFrequency,
        **_,
    ):
        """
        Args:
            num_samples (int): Number of samples per frame.
            in_dtype: Output dtype, "float32"/"float64" (or "float"/"double").
            startPhase (float): Phase of the first sample, in degrees.
            smoothingTime (float): Time to glide from startFrequency to targetFrequency, in ms; 0 starts
                at targetFrequency.
            samplingRate (int): Sampling rate in Hz.
            startFrequency (float): Frequency of the first sample, in Hz.
            targetFrequency (float): Frequency the signal glides to, in Hz.
        """
        self.num_samples = int(num_samples)
        self.dtype = np.dtype({"float": "float32", "double": "float64"}.get(str(in_dtype), str(in_dtype)))
        self.reset(startPhase, smoothingTime, samplingRate, startFrequency, targetFrequency)

    def reset(self, startPhase, smoothingTime, samplingRate, startFrequency, targetFrequency):
        """(Re)start the signal; every constant is rounded to the output precision, as the kernel does."""
        t = self.dtype.type
        self.two_pi = t(2.0 * np.pi)
        self.max_phase = t(MAX_PHASE)
        fs = t(samplingRate)
        self.phase = t(startPhase * t(np.pi) / 180.0)  # degrees to radians
        self.phase_inc_target = t(self.two_pi * targetFrequency / fs)
        if smoothingTime > 0:
            self.smoothing_coeff = t(1.0 - np.exp(-1.0 / (fs * smoothingTime / 1000.0)))
            self.phase_inc = t(self.two_pi * startFrequency / fs)
        else:
            # no glide: the start frequency is ignored
            self.smoothing_coeff = t(1.0)
            self.phase_inc = self.phase_inc_target
        self.one_minus_coeff = t(t(1.0) - self.smoothing_coeff)

    def exec(self):
        """Generate ONE frame and advance the phase and the phase increment.

        Returns:
            numpy.ndarray: num_samples output samples.
        """
        t = self.dtype.type
        out = np.zeros(self.num_samples, dtype=self.dtype)
        for i in range(self.num_samples):
            out[i] = 0.0 if np.abs(self.phase) > self.max_phase else np.sin(self.phase)
            # next phase, wrapped once at 2*pi
            self.phase = t(self.phase + self.phase_inc)
            if self.phase >= self.two_pi:
                self.phase = t(self.phase - self.two_pi)
            # next phase increment: one-pole glide towards the target
            self.phase_inc = t(self.phase_inc * self.one_minus_coeff + self.phase_inc_target * self.smoothing_coeff)
        return out
