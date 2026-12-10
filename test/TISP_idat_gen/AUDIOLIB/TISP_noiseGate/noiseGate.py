# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: Apache-2.0
"""Reference model of the noise gate (one source for the TISP test vectors and the TVM pyeval).

Per frame of C channels x B samples, in float32:
    level    per channel, chosen at build time by levelDetector:
               kBlockEnergy  e[c] = sum_n x[c, n]^2 / B                (AUDIOLIB_subBlockStatistics, average energy)
               kPeak         p[c] = max_n |x[c, n]|                    (AUDIOLIB_subBlockStatistics, maximum absolute)
               kRms          r[c] = a * e[c] + (1 - a) * r[c]          (kBlockEnergy, then a one-pole across frames)
    link     L = max_c e[c] (kBlockEnergy), max_c r[c] (kRms), (max_c p[c])^2 (kPeak)
    c        = attackCoeff if L > E else releaseCoeff                  (AUDIOLIB_envelopeDetector, one value per frame)
    E        = E + c * (L - E)
    decision open:   E < lower counts the hold down, the gate closes when it reaches 0; else the hold restarts
             closed: E > upper opens the gate and restarts the hold
    T        = 1 while open, floorGain while closed
    g[n]     = a * g[n-1] + (1 - a) * T, a the open pole when the gate opens, the close pole when it closes
             = T + (g[-1] - T) * a^(n+1)                               (T is constant within the frame)
    d        = the input delayed by lookaheadSamples per channel        (AUDIOLIB_delayNChannel, linear)
    out      = d[c, n] * g[n]                                          (AUDIOLIB_gainSmoothing, smooth fade)
with the coefficients of set():
    attackCoeff = 1 - exp(-1 / (fs * (attackTime / B)))                (float32 argument; times in seconds)
    lower       = 10^((thresholdDb - deltaDb) / 10)                     upper = 10^((thresholdDb + deltaDb) / 10)
                  both times 2 for kPeak, so that a sine of amplitude A reads A^2 / 2 in every mode
    holdBlocks  = (int) (holdTime * fs / B + 0.5)                       (float32, rounds half up)
    pole        = exp(-1 / (fs * ((time * 1000) / 1000)))               (openTime, closeTime)
    a (kRms)    = 1 - exp(-B / (fs * rmsTime))                          (build time)
The exp and pow arguments are float32; exp and pow themselves are taken in float64 and rounded once to float32.
The gain is taken in float64 in the closed form and rounded once per sample: a float32 recursion stops moving once
(1 - a) * |T - g| is below half an ulp of g. The optimized kernels compute the gain in float32 closed form and sum the
energy in another order, so the node matches this model within float rounding, not bit for bit.
The gate starts closed at gain floorGain, with the levels and the delay line at 0; all of it carries across frames.
Bypass copies the input to the output undelayed; switching bypass on clears the state (reset), so the gate
restarts closed when bypass is switched off.
"""

import numpy as np

f32 = np.float32

K_BLOCK_ENERGY = 0
K_PEAK = 1
K_RMS = 2


class NoiseGate:
    """Stateful model: build once per node, call exec() once per frame."""

    def __init__(
        self,
        *,
        num_samples,
        num_channels,
        in_dtype="float32",
        samplingRate=48000,
        levelDetector=K_BLOCK_ENERGY,
        rmsTime=0.005,
        lookaheadSamples=144,
        thresholdDb=-40.0,
        deltaDb=3.0,
        holdTime=0.1,
        attackTime=0.005,
        releaseTime=0.02,
        openTime=0.001,
        closeTime=0.02,
        floorGain=0.01,
        bypassMode=0,
        **_,
    ):
        self.num_samples = int(num_samples)
        self.num_channels = int(num_channels)
        self.dtype = np.dtype(in_dtype)
        self.samplingRate = int(samplingRate)
        self.levelDetector = int(levelDetector)
        self.lookaheadSamples = int(lookaheadSamples)
        self.rmsCoeff = self.rms_coeff(rmsTime, self.samplingRate, self.num_samples)
        self.set(thresholdDb, deltaDb, holdTime, attackTime, releaseTime, openTime, closeTime, floorGain, bypassMode)
        self.reset()

    def reset(self):
        """State after construction: gate closed at the floor gain, levels and delay line at 0."""
        self.rms = np.zeros(self.num_channels, dtype=f32)
        self.energy = f32(0.0)
        self.isOpen = 0
        self.holdCount = 0
        self.target = self.floorGain
        self.pole = self.closeCoeff
        self.currentGain = self.floorGain
        self.delayLine = np.zeros((self.num_channels, self.lookaheadSamples), dtype=f32)

    @staticmethod
    def rms_coeff(time, sampling_rate, block_size):
        """Coefficient of the kRms one-pole, one step per frame."""
        arg = f32(-f32(block_size)) / (f32(sampling_rate) * f32(time))
        return f32(f32(1.0) - f32(np.exp(np.float64(arg))))

    @staticmethod
    def level_coeff(time, sampling_rate, block_size):
        """Coefficient of the level, updated once per frame: AUDIOLIB_envelopeDetector_set with time / B."""
        arg = f32(-1.0) / (f32(sampling_rate) * (f32(time) / f32(block_size)))
        return f32(1.0) - f32(np.exp(np.float64(arg)))

    @staticmethod
    def fade_coeff(time, sampling_rate):
        """Per-sample pole of the gain fade, as AUDIOLIB_gainSmoothing_set computes it from fadeTime in ms."""
        time_constant = f32(f32(f32(time) * f32(1000.0)) / f32(1000.0))
        return f32(np.exp(np.float64(f32(-1.0) / (f32(sampling_rate) * time_constant))))

    @staticmethod
    def threshold(db):
        return f32(np.power(10.0, np.float64(f32(db) / f32(10.0))))

    def set(self, thresholdDb, deltaDb, holdTime, attackTime, releaseTime, openTime, closeTime, floorGain,
            bypassMode=0):
        """Same as the node's setParams(kAll) (times in seconds): new coefficients, the state is kept; the fade
        restarts from the current gain towards the target of the current decision with the new floor and times.
        Switching bypass on clears the state, as the node's setParams does."""
        isBypassOn = hasattr(self, "bypassMode") and (self.bypassMode == 0) and (int(bypassMode) != 0)
        scale = f32(2.0) if self.levelDetector == K_PEAK else f32(1.0)
        self.attackCoeff = self.level_coeff(attackTime, self.samplingRate, self.num_samples)
        self.releaseCoeff = self.level_coeff(releaseTime, self.samplingRate, self.num_samples)
        self.lower = f32(scale * self.threshold(f32(thresholdDb) - f32(deltaDb)))
        self.upper = f32(scale * self.threshold(f32(thresholdDb) + f32(deltaDb)))
        self.holdBlocks = int(f32(f32(f32(f32(holdTime) * f32(self.samplingRate)) / f32(self.num_samples))
                                  + f32(0.5)))
        self.openCoeff = self.fade_coeff(openTime, self.samplingRate)
        self.closeCoeff = self.fade_coeff(closeTime, self.samplingRate)
        self.floorGain = f32(floorGain)
        self.bypassMode = int(bypassMode)
        if hasattr(self, "holdCount"):
            # a hold already counting down is cut to the new hold time
            self.holdCount = min(self.holdCount, self.holdBlocks)
        if hasattr(self, "isOpen"):
            self.target = f32(1.0) if self.isOpen else self.floorGain
            self.pole = self.openCoeff if self.isOpen else self.closeCoeff
        if isBypassOn:
            self.reset()

    def level(self, x):
        """Linked level of one frame (kPeak: the peak squared, the 1/2 is in the thresholds)."""
        if self.levelDetector == K_PEAK:
            p = np.max(np.abs(x), axis=1)
            pmax = f32(np.max(p))
            return f32(pmax * pmax)
        sq = (x * x).astype(f32)
        e = np.empty(self.num_channels, dtype=f32)
        invB = f32(f32(1.0) / f32(self.num_samples))
        for c in range(self.num_channels):
            acc = f32(0.0)
            for v in sq[c]:  # sample by sample, as the natural C sums
                acc = f32(acc + v)
            e[c] = f32(acc * invB)
        if self.levelDetector == K_RMS:
            om = f32(f32(1.0) - self.rmsCoeff)
            self.rms = (self.rmsCoeff * e + om * self.rms).astype(f32)
            e = self.rms
        return f32(np.max(e))

    def control(self, x):
        """Level, hysteresis and hold of one frame; a new target restarts the fade from the current gain."""
        L = self.level(x)
        c = self.attackCoeff if L > self.energy else self.releaseCoeff
        self.energy = f32(self.energy + f32(c * f32(L - self.energy)))
        below = int(self.energy < self.lower)
        above = int(self.energy > self.upper)
        count = self.holdCount - 1 if below else self.holdBlocks
        isOpen = int(count > 0) if self.isOpen else above
        self.holdCount = count if self.isOpen else self.holdBlocks
        if isOpen != self.isOpen:
            self.pole = self.openCoeff if isOpen else self.closeCoeff
            self.target = f32(1.0) if isOpen else self.floorGain
        self.isOpen = isOpen

    def ramp(self):
        """Gain of one frame, B values."""
        g = np.empty(self.num_samples, dtype=f32)
        pole = np.float64(self.pole)
        delta = np.float64(self.currentGain) - np.float64(self.target)
        power = np.float64(1.0)
        for n in range(self.num_samples):
            power = power * pole
            g[n] = f32(np.float64(self.target) + delta * power)
        self.currentGain = g[-1]
        return g

    def delay(self, x):
        """The frame delayed by lookaheadSamples per channel."""
        line = np.concatenate([self.delayLine, x], axis=1)
        self.delayLine = line[:, self.num_samples:]
        return line[:, : self.num_samples]

    def exec(self, x):
        """x: [num_channels, num_samples] (planar). Returns [num_channels, num_samples]."""
        x = np.asarray(x, dtype=f32).reshape(self.num_channels, self.num_samples)
        if self.bypassMode != 0:
            return x.copy()
        self.control(x)
        g = self.ramp()
        return (self.delay(x) * g[np.newaxis, :]).astype(f32)

    # ------------------------------------------------------------------ test signals
    def generate_inputs(self, *, num_blocks, signal="steps", thresholdDb=-40.0):
        """Test frames [num_blocks, num_channels, num_samples] in float32 (rows are channels).
        steps:      noise whose level alternates every quarter of the frames between thresholdDb + 12 dB and
                    thresholdDb - 24 dB (starting loud), so the gate opens, closes, opens and closes.
        chatter:    noise whose level swings thresholdDb + 4 sin(2 pi k / 40) dB, across both hysteresis bounds.
        bursts:     a tone thresholdDb + 15 dB in bursts of 20 frames with gaps of 5, 30 and 60 frames over noise
                    thresholdDb - 20 dB, on channel 0 only (the others carry the noise): gaps shorter than the hold
                    keep the gate open, the max link opens it for every channel.
        storyboard: one channel, 48 kHz: three voiced words over a -46 dB hiss, then a noise burst between the
                    two thresholds during the pause (the example of the design note)."""
        B, C = self.num_samples, self.num_channels
        if signal == "storyboard":
            return self.storyboard(num_blocks)
        k = np.arange(num_blocks)
        noise = np.random.standard_normal((num_blocks, C, B))
        if signal == "bursts":
            floor = noise * 10.0 ** ((thresholdDb - 20.0) / 20.0)
            on = np.zeros(num_blocks, dtype=bool)
            start = 10
            for gap in (5, 30, 60, 5, 30, 60):
                on[start : start + 20] = True
                start += 20 + gap
            n = np.arange(num_blocks * B).reshape(num_blocks, B)
            tone = np.sqrt(2.0) * 10.0 ** ((thresholdDb + 15.0) / 20.0) * np.sin(2 * np.pi * 1000.0 * n / 48000.0)
            floor[:, 0, :] += tone * on[:, None]
            return floor.astype(f32)
        level_db = np.empty(num_blocks)
        if signal == "chatter":
            level_db[:] = thresholdDb + 4.0 * np.sin(2 * np.pi * k / 40.0)
        else:
            quarter = max(1, num_blocks // 4)
            level_db[:] = np.where((k // quarter) % 2 == 0, thresholdDb + 12.0, thresholdDb - 24.0)
        rms = 10.0 ** (level_db / 20.0)  # energy in dB is 20 log10 of the RMS
        return (noise * rms[:, None, None]).astype(f32)

    @staticmethod
    def storyboard(num_blocks, block_size=32):
        """The design note's storyboard signal (seed 7), cut to num_blocks frames of block_size samples."""
        fs = 48000
        words = [(0.20, 0.45), (0.55, 0.85), (0.95, 1.20)]
        burst = (2.15, 2.40)
        n_total = int(2.8 * fs) // block_size * block_size
        t = np.arange(n_total) / fs
        rng = np.random.default_rng(7)
        noise = rng.standard_normal(n_total) * 10 ** (-46 / 20)
        noise[(t > burst[0]) & (t < burst[1])] *= 10 ** (6.6 / 20)
        speech = np.zeros(n_total)
        for a, b in words:
            m = (t >= a) & (t < b)
            ph = 2 * np.pi * 140 * (t[m] - a)
            speech[m] = 0.25 * np.sin(np.pi * (t[m] - a) / (b - a)) ** 0.5 * (
                np.sin(ph) + 0.5 * np.sin(2 * ph + 1) + 0.3 * np.sin(3 * ph + 2)
            )
        x = (speech + noise).astype(f32)
        return x[: num_blocks * block_size].reshape(num_blocks, 1, block_size)
