# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: Apache-2.0
"""Reference model of the dynamic range compressor (one source for the TISP test vectors and the TVM pyeval).

Per frame of C channels x B samples, in float32 (frames are [C, B] planar, or [B, C] with is_interleaved; the math is
the same):
    level    per channel, chosen at build time by levelDetector (a sine of amplitude A reads A^2 / 2 in every mode):
               kBlockEnergy  e[c] = sum_n x[c, n]^2 / B                (AUDIOLIB_subBlockStatistics, average energy)
               kPeak         e[c] = (max_n |x[c, n]|)^2 / 2            (AUDIOLIB_subBlockStatistics, maximum absolute)
               kRms          r[c] = a * e[c] + (1 - a) * r[c]          (kBlockEnergy, then a one-pole across frames)
    clamp    every level (and the kept kRms level) to [0, FLT_MAX] on its bits: a NaN or Inf level reads FLT_MAX
    link     linkMode 0: every channel takes the maximum over the channels; 1: each channel keeps its own level
    L[c]     = 10 log10(2) * log2(level[c] + 1e-30), log2 = e + x * cubic(x) from the float bits (exponent e,
               mantissa 1 + x)                                          (inline in the node)
    law      Gt = (1 / ratio - 1) * (k^2 / (2 W) + max(L - T - W / 2, 0)) + makeupDb, k = min(max(L - T + W / 2, 0), W)
             (W = kneeDb, T = thresholdDb; W = 0 is the hard knee (1 / ratio - 1) * max(L - T, 0))
    gain dB  G[c] = G[c] + c * (Gt - G[c]), c = attackCoeff while Gt < G[c] (more reduction), else releaseCoeff
    gain     gT[c] = 10^(G[c] / 20) = 2^t, t = G log2(10) / 20 = n + f: 2^n * quartic(f)  (inline in the node)
    ramp     g[c, n] = g0[c] + (gT[c] - g0[c]) * (n + 1) / B, g0 the last gain of the previous frame
    d        = the input delayed by lookaheadSamples per channel
    out      = d[c, n] * g[c, n]                         (d and out: AUDIOLIB_delayNChannelGain, circular)
with the coefficients of set():
    attackCoeff = 1 - exp(-B / (fs * attackTime))                     (times in seconds, exp in float64, rounded once)
    a (kRms)    = 1 - exp(-B / (fs * rmsTime))                          (build time)
The node starts at the gain of silence, G = makeupDb and g0 = 10^(makeupDb / 20), with the levels and the delay line
at 0; all of it carries across frames, and set() keeps it. The level in dB and the linear gain use the node's own
polynomials in the node's operation order; the kernel sums the energy in another order, so the node matches this model
within float rounding, not bit for bit.
Bypass copies the input to the output undelayed; switching bypass on clears the state (reset), so the compressor
restarts fresh when bypass is switched off.
"""

import numpy as np

f32 = np.float32

K_BLOCK_ENERGY = 0
K_PEAK = 1
K_RMS = 2


class DynamicRangeCompressor:
    """Stateful model: build once per node, call exec() once per frame."""

    def __init__(
        self,
        *,
        num_samples,
        num_channels,
        in_dtype="float32",
        is_interleaved=0,
        samplingRate=48000,
        levelDetector=K_RMS,
        rmsTime=0.01,
        lookaheadSamples=240,
        thresholdDb=-20.0,
        ratio=4.0,
        kneeDb=0.0,
        attackTime=0.005,
        releaseTime=0.05,
        makeupDb=0.0,
        linkMode=0,
        bypassMode=0,
        **_,
    ):
        self.num_samples = int(num_samples)
        self.num_channels = int(num_channels)
        self.dtype = np.dtype(in_dtype)
        self.is_interleaved = bool(is_interleaved)
        self.samplingRate = int(samplingRate)
        self.levelDetector = int(levelDetector)
        self.lookaheadSamples = int(lookaheadSamples)
        self.rmsCoeff = self.coeff(rmsTime, self.samplingRate, self.num_samples)
        self.ramp = np.array([(n + 1) / self.num_samples for n in range(self.num_samples)], dtype=f32)
        self.set(thresholdDb, ratio, kneeDb, attackTime, releaseTime, makeupDb, linkMode, bypassMode)
        self.reset()

    def reset(self):
        """State after construction: gain makeupDb, ramp start 10^(makeupDb / 20), levels and delay line at 0."""
        C = self.num_channels
        self.rms = np.zeros(C, dtype=f32)
        self.gainDb = np.full(C, f32(self.makeupDb), dtype=f32)
        self.gainPrev = np.full(C, f32(10.0 ** (np.float64(self.makeupDb) / 20.0)), dtype=f32)
        self.delayLine = np.zeros((C, self.lookaheadSamples), dtype=f32)

    @staticmethod
    def coeff(time, sampling_rate, block_size):
        """One-pole coefficient of a time constant, one step per frame of block_size samples."""
        return f32(1.0 - np.exp(-np.float64(block_size) / (np.float64(sampling_rate) * np.float64(f32(time)))))

    def set(self, thresholdDb, ratio, kneeDb, attackTime, releaseTime, makeupDb, linkMode=0, bypassMode=0):
        """Same as the node's setParams(kAll) (times in seconds): new coefficients, the state is kept; switching
        bypass on clears it, as the node's setParams does."""
        isBypassOn = hasattr(self, "bypassMode") and (self.bypassMode == 0) and (int(bypassMode) != 0)
        self.thresholdDb = f32(thresholdDb)
        self.slope = f32(f32(1.0) / f32(ratio) - f32(1.0))
        self.kneeDb = f32(kneeDb)
        self.halfKnee = f32(self.kneeDb * f32(0.5))
        self.kneeScale = f32(f32(1.0) / f32(f32(2.0) * self.kneeDb)) if self.kneeDb > 0 else f32(0.0)
        self.attackCoeff = self.coeff(attackTime, self.samplingRate, self.num_samples)
        self.releaseCoeff = self.coeff(releaseTime, self.samplingRate, self.num_samples)
        self.makeupDb = f32(makeupDb)
        self.linkMode = int(linkMode)
        self.bypassMode = int(bypassMode)
        if isBypassOn:
            self.reset()

    @staticmethod
    def clamp_bits(v):
        """Bits of float32 values without the sign bit, clamped to FLT_MAX (a NaN of either sign or Inf -> FLT_MAX)."""
        return np.minimum(np.asarray(v, dtype=f32).view(np.int32) & 0x7FFFFFFF, 0x7F7FFFFF).astype(np.int32)

    def level(self, x):
        """Level of each channel after the clamp and the link, with the 1e-30 that keeps the dB finite."""
        with np.errstate(over="ignore", invalid="ignore"):
            if self.levelDetector == K_PEAK:
                p = np.max(np.abs(x), axis=1).astype(f32)
                e = (p * (f32(0.5) * p)).astype(f32)
            else:
                invB = f32(f32(1.0) / f32(self.num_samples))
                e = np.empty(self.num_channels, dtype=f32)
                for c in range(self.num_channels):
                    acc = f32(0.0)
                    for v in (x[c] * x[c]).astype(f32):  # sample by sample, as the natural C sums
                        acc = f32(acc + v)
                    e[c] = f32(acc * invB)
                if self.levelDetector == K_RMS:
                    a = self.rmsCoeff
                    r = (a * e + f32(f32(1.0) - a) * self.rms).astype(f32)
                    self.rms = self.clamp_bits(r).view(f32)
                    e = self.rms
            bits = self.clamp_bits(e)
            if self.linkMode == 0:
                bits[:] = np.max(bits)
            return (bits.view(f32) + f32(1e-30)).astype(f32)

    @staticmethod
    def level_db(e):
        """10 log10(2) * log2(e): log2 = exponent + x * cubic(x), mantissa 1 + x, in the node's operation order."""
        bits = np.asarray(e, dtype=f32).view(np.int32)
        x = ((bits & 0x007FFFFF) | 0x3F800000).astype(np.int32).view(f32) - f32(1.0)
        ex = ((bits >> 23) - 127).astype(f32)
        cubic = ((f32(-0.0828558035) * x + f32(0.321871447)) * x - f32(0.677739137)) * x + f32(1.43863745)
        return (f32(3.010299957) * (ex + x * cubic)).astype(f32)

    @staticmethod
    def db_to_gain(g):
        """10^(g / 20) = 2^t, t = n + f, n = round(t): 2^n * quartic(f), in the node's operation order."""
        t = (np.asarray(g, dtype=f32) * f32(0.1660964047)).astype(f32)
        n = ((t + f32(12582912.0)) - f32(12582912.0)).astype(f32)
        fr = (t - n).astype(f32)
        p = ((((f32(0.00967604675) * fr + f32(0.0559221193)) * fr + f32(0.240221072)) * fr + f32(0.693121024)) * fr
             + f32(1.00000008)).astype(f32)
        return (p.view(np.int32) + n.astype(np.int32) * np.int32(8388608)).astype(np.int32).view(f32)

    def gain(self, e):
        """Target gain of each channel for this frame (linear), after the attack/release step in dB."""
        L = self.level_db(e)
        k = np.minimum(np.maximum(L - self.thresholdDb + self.halfKnee, f32(0.0)), self.kneeDb).astype(f32)
        over = np.maximum(L - self.thresholdDb - self.halfKnee, f32(0.0)).astype(f32)
        Gt = (self.slope * (k * k * self.kneeScale + over) + self.makeupDb).astype(f32)
        isAttack = (Gt < self.gainDb).astype(f32)
        c = (self.releaseCoeff + (self.attackCoeff - self.releaseCoeff) * isAttack).astype(f32)
        self.gainDb = (self.gainDb + c * (Gt - self.gainDb)).astype(f32)
        return self.db_to_gain(self.gainDb)

    def delay(self, x):
        """The frame delayed by lookaheadSamples per channel."""
        line = np.concatenate([self.delayLine, x], axis=1)
        self.delayLine = line[:, self.num_samples:]
        return line[:, : self.num_samples]

    def exec(self, x):
        """x: [num_channels, num_samples] (planar) or [num_samples, num_channels] (is_interleaved). Returns the
        same shape."""
        if self.is_interleaved:
            x = np.asarray(x, dtype=f32).reshape(self.num_samples, self.num_channels).T
        else:
            x = np.asarray(x, dtype=f32).reshape(self.num_channels, self.num_samples)
        if self.bypassMode != 0:
            y = x.copy()
        else:
            gT = self.gain(self.level(x))
            g0 = self.gainPrev
            diff = (gT - g0).astype(f32)
            g = (g0[:, None] + diff[:, None] * self.ramp[None, :]).astype(f32)
            self.gainPrev = (g0 + diff).astype(f32)
            y = (self.delay(x) * g).astype(f32)
        return np.ascontiguousarray(y.T) if self.is_interleaved else y

    # ------------------------------------------------------------------ test signals
    def generate_inputs(self, *, num_blocks, signal="steps", thresholdDb=-20.0):
        """Test frames [num_blocks, num_channels, num_samples] in float32 (rows are channels).
        steps:  a 1 kHz tone per channel whose level alternates every quarter of the frames between thresholdDb + 12 dB
                and thresholdDb - 12 dB (starting quiet), so the gain attacks and releases twice; channel c is c * 3 dB
                quieter, so the link matters.
        bursts: noise thresholdDb - 20 dB with 1 kHz bursts thresholdDb + 15 dB of 5, 20 and 60 frames on channel 0
                only (the others carry the noise).
        ramp:   noise whose level rises from thresholdDb - 30 dB to thresholdDb + 15 dB and falls back, across the knee.
        fullscale: a 1 kHz tone of amplitude 1 (-3 dB) for the first half of the frames, then thresholdDb - 10 dB, so a
                low threshold and a high ratio drive the gain far below -38 dB and back; channel c is c * 3 dB quieter."""
        B, C = self.num_samples, self.num_channels
        k = np.arange(num_blocks)
        n = np.arange(num_blocks * B).reshape(num_blocks, B)
        sine = np.sqrt(2.0) * np.sin(2 * np.pi * 1000.0 * n / 48000.0)
        if signal == "bursts":
            x = np.random.standard_normal((num_blocks, C, B)) * 10.0 ** ((thresholdDb - 20.0) / 20.0)
            on = np.zeros(num_blocks, dtype=bool)
            start = 10
            for length in (5, 20, 60, 5, 20, 60):
                on[start : start + length] = True
                start += length + 40
            x[:, 0, :] += 10.0 ** ((thresholdDb + 15.0) / 20.0) * sine * on[:, None]
            return x.astype(f32)
        if signal == "fullscale":
            level_db = np.where(k < max(1, num_blocks // 2), 0.0, thresholdDb - 10.0)
            x = np.empty((num_blocks, C, B))
            for c in range(C):
                x[:, c, :] = sine / np.sqrt(2.0) * 10.0 ** ((level_db[:, None] - 3.0 * c) / 20.0)
            return x.astype(f32)
        if signal == "ramp":
            half = max(1, num_blocks // 2)
            level_db = thresholdDb - 30.0 + 45.0 * np.minimum(k, 2 * half - k) / half
            x = np.random.standard_normal((num_blocks, C, B)) * 10.0 ** (level_db / 20.0)[:, None, None]
            return x.astype(f32)
        quarter = max(1, num_blocks // 4)
        level_db = np.where((k // quarter) % 2 == 0, thresholdDb - 12.0, thresholdDb + 12.0)
        rms = 10.0 ** (level_db / 20.0)
        x = np.empty((num_blocks, C, B))
        for c in range(C):
            x[:, c, :] = sine * rms[:, None] * 10.0 ** (-3.0 * c / 20.0)
        return x.astype(f32)
