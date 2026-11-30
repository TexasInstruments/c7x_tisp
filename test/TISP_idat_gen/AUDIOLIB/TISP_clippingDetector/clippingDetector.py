# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: Apache-2.0
"""Reference model of the clipping detector (one source for the TISP test vectors and the TVM pyeval).

Per frame and channel, in float32 exactly as the kernel:
    peak       = min(max_n |x[c, n]|, 2^126)             (|x| as the IEEE pattern & 0x7FFFFFFF)
    alpha      = attackCoeff if value < peak else releaseCoeff
    next       = peak * alpha + value * (1 - alpha)
    value      = peak if next == value else next         (a stalled step lands on the peak)
    raised     = thresholdCoeff <= value
    isClipping = raised or holdCount > 0
    holdCount  = holdFrames if raised else max(holdCount - 1, 0)
with the coefficients of set():
    Tms            = T * 1000                                    (float32; T in seconds, converted once)
    coeff(T)       = 1                                           if Tms * fs < 100 * N
                   = 1 - exp(-1000 / (Tms * (fs / N)))           otherwise (N = block size)
    thresholdCoeff = exp(thresholdDb * 0.115129255)
    holdFrames     = ceil(holdTms * fs / (N * 1000))             (float64, holdTms = holdTime * 1000 in float32)
The exp arguments are float32; exp itself is taken in float64 and rounded once to float32.
"""

import math

import numpy as np

class ClippingDetector:
    """Stateful model: build once per node, call exec() once per frame."""

    ABS_MASK = np.uint32(0x7FFFFFFF)
    PEAK_CLAMP_BITS = np.uint32(0x7E800000)  # 2^126

    def __init__(
        self,
        *,
        num_samples,
        num_channels,
        in_dtype="float32",
        is_interleaved=False,
        samplingRate=48000,
        thresholdDb=0.0,
        attackTime=0.005,
        releaseTime=0.1,
        holdTime=0.0,
        **_,
    ):
        self.num_samples = int(num_samples)
        self.num_channels = int(num_channels)
        self.dtype = np.dtype(in_dtype)
        self.is_interleaved = bool(is_interleaved)
        self.samplingRate = float(samplingRate)
        self.value = np.zeros(self.num_channels, dtype=np.float32)
        self.holdCount = np.zeros(self.num_channels, dtype=np.int32)
        self.set(thresholdDb, attackTime, releaseTime, holdTime)

    @staticmethod
    def smoother_coeff(time, sampling_rate, block_size):
        """Coefficient of a one-pole smoother updated once per block, time in seconds, float32 arithmetic."""
        f32 = np.float32
        time_ms, fs, n = f32(time) * f32(1000.0), f32(sampling_rate), f32(block_size)
        if not (time_ms * fs < f32(100.0) * n):
            arg = f32(-1000.0) / (time_ms * (fs / n))
            return f32(1.0) - f32(np.exp(np.float64(arg)))
        return f32(1.0)

    @staticmethod
    def threshold_coeff(threshold_db):
        return np.float32(np.exp(np.float64(np.float32(threshold_db) * np.float32(0.115129255))))

    @staticmethod
    def hold_frames(hold_time, sampling_rate, block_size):
        hold_ms = np.float32(hold_time) * np.float32(1000.0)
        hold = np.float64(hold_ms) * np.float64(np.float32(sampling_rate))
        return int(math.ceil(hold / (np.float64(block_size) * np.float64(1000.0))))

    def set(self, thresholdDb, attackTime, releaseTime, holdTime=0.0):
        """Same as the kernel's set() (times in seconds): new coefficients, the envelope and the hold count are kept."""
        self.attackCoeff = self.smoother_coeff(attackTime, self.samplingRate, self.num_samples)
        self.releaseCoeff = self.smoother_coeff(releaseTime, self.samplingRate, self.num_samples)
        self.thresholdCoeff = self.threshold_coeff(thresholdDb)
        self.holdFrames = self.hold_frames(holdTime, self.samplingRate, self.num_samples)

    def generate_inputs(self, *, num_blocks):
        """Test frames [num_blocks, frame shape] in the sample data type: the first three blocks overload (peaks up to
        +2.3 dBFS), then the level drops to about -8 dBFS; from six blocks on, the last two blocks are a 0 dBFS hard
        clip, and from seven blocks on, block 5 holds +Inf in channel 0."""
        shape = (self.num_samples, self.num_channels) if self.is_interleaved else (self.num_channels, self.num_samples)
        in0 = np.empty((num_blocks,) + shape, dtype=self.dtype)
        for n in range(num_blocks):
            gain = 1.3 if n < 3 else 0.4
            in0[n] = np.random.uniform(low=-gain, high=gain, size=shape).astype(self.dtype)
            if num_blocks >= 6 and n >= num_blocks - 2:
                in0[n] = np.where(in0[n] < 0, -1.0, 1.0).astype(self.dtype)
            if num_blocks >= 7 and n == 5:
                sample = min(1, self.num_samples - 1)
                in0[n].reshape(-1)[sample * self.num_channels if self.is_interleaved else sample] = np.inf
        return in0

    def peaks(self, x):
        """Peak |x| per channel as float32, with the kernel's integer-domain max and clamp."""
        planar = np.asarray(x).T if self.is_interleaved else np.asarray(x)
        if self.dtype == np.float64:
            planar = planar.astype(np.float32)  # the kernel keeps the envelope in float32
        bits = planar.astype(np.float32).view(np.uint32) & self.ABS_MASK
        peak_bits = np.minimum(bits.max(axis=1), self.PEAK_CLAMP_BITS).astype(np.uint32)
        return peak_bits.view(np.float32)

    def exec(self, x):
        """x: [num_channels, num_samples] (planar) or [num_samples, num_channels] (interleaved).
        Returns isClipping as int32: [num_channels, 1] planar, [1, num_channels] interleaved."""
        peak = self.peaks(x)
        one = np.float32(1.0)
        attack = self.value < peak
        coeff = np.where(attack, self.attackCoeff, self.releaseCoeff).astype(np.float32)
        one_minus = np.where(attack, one - self.attackCoeff, one - self.releaseCoeff).astype(np.float32)
        nxt = (peak * coeff + self.value * one_minus).astype(np.float32)
        self.value = np.where(nxt == self.value, peak, nxt).astype(np.float32)
        raised = self.thresholdCoeff <= self.value
        flags = (raised | (self.holdCount > 0)).astype(np.int32)
        self.holdCount = np.where(raised, self.holdFrames, np.maximum(self.holdCount - 1, 0)).astype(np.int32)
        return flags.reshape(1, -1) if self.is_interleaved else flags.reshape(-1, 1)
