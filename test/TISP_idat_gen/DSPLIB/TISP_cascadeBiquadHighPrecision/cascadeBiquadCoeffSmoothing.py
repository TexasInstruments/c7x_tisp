# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

"""Bit-exact float32 model of the DSPLIB_cascadeBiquadCoeffSmoothing kernel (PDaSEN path, linear ramp).

Per stage the kernel stores 5 parameters [k, g1, g2, Gaa, r]:
    k   = b0
    g1  = H(z = 1),  g2 = H(z = -1)   (sliding edges, signed)
    Gaa = -a1 / 2
    r   = sign(Gab) * sqrt(|Gab|),  Gab = a1^2 / 4 - a2          (pole path)
All five are interpolated linearly. The coefficients of one point on the ramp are rebuilt from them with
no divide and no square root. The functions below fix the order of every operation: the C code follows
the same order (DSPLIB_cascadeBiquadCoeffSmoothing_priv.h, and src/common/DSPLIB_biquadCoeffUtils.h for
convert_stage), so natc, opt and this model agree bit for bit.
All functions work on arrays [..., 5].
"""

import numpy as np

f32 = np.float32

NUM_COEFS = 5
IDX_B0, IDX_B1, IDX_B2, IDX_A1, IDX_A2 = range(5)  # raw: [b0, b1, b2, a1, a2]
IDX_FB, IDX_GAA, IDX_GAB, IDX_K, IDX_FA = range(5)  # HP:  [Fb, Gaa, Gab, K, Fa]
IDX_PK, IDX_PG1, IDX_PG2, IDX_PGAA, IDX_PR = range(5)  # params: [k, g1, g2, Gaa, r]

OUT_HP = 0
OUT_DF = 1

MIN_SMOOTHING_COEFF = 1.0e-9


def _cols(x):
    x = np.asarray(x, dtype=np.float64)
    return [x[..., i] for i in range(NUM_COEFS)]


def convert_stage(raw):
    """Raw [b0, b1, b2, a1, a2] to HP [Fb, Gaa, Gab, K, Fa]: fp64, rounded once (same as the CBHP model)."""
    b0, b1, b2, a1, a2 = _cols(np.asarray(raw, dtype=f32))
    fb = (((0.5 * a1) * a1) * b0 - (0.5 * a1) * b1) + (b2 - a2 * b0)
    gaa = -0.5 * a1
    gab = (0.25 * a1) * a1 - a2
    fa = b1 - a1 * b0
    return np.stack([fb, gaa, gab, b0, fa], axis=-1).astype(f32)


def check_stage(raw, needHpPoles):
    """A valid stage, see Coefficient requirements in the kernel header: finite, direct form strictly stable
    and, when needHpPoles, the rounded HP form strictly stable too, and fp32 parameters. The kernel does not
    check it; the generator uses it to draw valid stages. Returns a bool array [...]."""
    raw = np.asarray(raw, dtype=f32)
    b0, b1, b2, a1, a2 = _cols(raw)
    ok = np.all(np.isfinite(raw), axis=-1)
    with np.errstate(all="ignore"):
        ok &= (np.abs(a2) < 1.0) & (np.abs(a1) < (1.0 + a2))
        if needHpPoles:
            hp = convert_stage(raw).astype(np.float64)
            gaa, gab = hp[..., IDX_GAA], hp[..., IDX_GAB]
            ha1 = -2.0 * gaa
            ha2 = (gaa * gaa) - gab
            ok &= (np.abs(ha2) < 1.0) & (np.abs(ha1) < (1.0 + ha2))
        par = raw_to_params(raw)
        ok &= np.all(np.isfinite(par), axis=-1)
    return ok


def raw_to_params(raw):
    """[b0, b1, b2, a1, a2] -> [k, g1, g2, Gaa, r] as float32. Done in set: 1 sqrt, 2 divides per stage."""
    b0, b1, b2, a1, a2 = _cols(np.asarray(raw, dtype=f32))
    with np.errstate(all="ignore"):
        gaa = -0.5 * a1
        gab = (0.25 * a1) * a1 - a2
        r = np.where(gab > 0.0, np.sqrt(np.abs(gab)), np.where(gab < 0.0, -np.sqrt(np.abs(gab)), 0.0))
        d1 = (1.0 + a1) + a2
        dm = (1.0 - a1) + a2
        g1 = ((b0 + b1) + b2) / d1
        g2 = ((b0 - b1) + b2) / dm
    return np.stack([b0, g1, g2, gaa, r], axis=-1).astype(f32)


def params_at(start, target, progress):
    """Point on the ramp, float64: target + progress * (start - target). progress 1 = start, 0 = target."""
    s = np.asarray(start, dtype=f32).astype(np.float64)
    t = np.asarray(target, dtype=f32).astype(np.float64)
    return t + progress * (s - t)


def params_to_raw(par):
    """Parameters (float64) -> raw [b0, b1, b2, a1, a2] (float64)."""
    k, g1, g2, gaa, r = _cols(par)
    gab = r * np.abs(r)
    d1 = ((1.0 - gaa) * (1.0 - gaa)) - gab
    dm = ((1.0 + gaa) * (1.0 + gaa)) - gab
    n1 = g1 * d1
    nm = g2 * dm
    b1 = 0.5 * (n1 - nm)
    b2 = 0.5 * (n1 + nm) - k
    a1 = -2.0 * gaa
    a2 = (gaa * gaa) - gab
    return np.stack([k, b1, b2, a1, a2], axis=-1)


def params_to_hp(par):
    """Parameters (float64) -> HP [Fb, Gaa, Gab, K, Fa] (float64). Gaa and Gab come straight from the
    parameters: no 1 + a1 + a2 or a1^2 / 4 - a2 cancellation near z = 1."""
    k, g1, g2, gaa, r = _cols(par)
    gab = r * np.abs(r)
    raw = params_to_raw(par)
    b0, b1, b2 = raw[..., 0], raw[..., 1], raw[..., 2]
    fb = ((gaa * gaa + gab) * b0 + gaa * b1) + b2
    fa = b1 + (2.0 * gaa) * b0
    return np.stack([fb, gaa, gab, b0, fa], axis=-1)


def calc_smoothing_coeff(rampTimeMs, sampleRate, blockSize):
    """Mirror of DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff(): 1 / N, N = blocks of the ramp."""
    n = max(1.0, np.ceil((float(rampTimeMs) * 1.0e-3) * float(sampleRate) / float(blockSize)))
    c = f32(1.0 / n)
    if n * float(c) < 1.0:
        c = np.nextafter(c, f32(2.0))
    return c


class DSPLIB_cascadeBiquadCoeffSmoothing:
    """Model of the kernel. Arrays are [numSets, numStages, 5] float32; the kernel's buffers are the
    transposed [numStages * 5][numSets] rows."""

    def __init__(self, numStages, numChannels, enableNChCoeffs, outFormat, smoothingCoeff):
        self.numStages = numStages
        self.numSets = numChannels if enableNChCoeffs else 1
        self.outFormat = outFormat
        self.smoothingCoeff = f32(smoothingCoeff)
        shape = (self.numSets, numStages, NUM_COEFS)
        self.startPar = np.zeros(shape, dtype=f32)
        self.targetPar = np.zeros(shape, dtype=f32)
        self.targetOut = np.zeros(shape, dtype=f32)  # target in the output format, written on the last step
        self.targetRaw = np.zeros(shape, dtype=f32)  # target as set, for the consumers' fp64 references
        self.out = np.zeros(shape, dtype=f32)  # what the consumer reads
        self.progress = 0.0
        self.updateActive = False
        self.coeffsLoaded = False

    def _map(self, raw):
        return convert_stage(raw) if self.outFormat == OUT_HP else np.asarray(raw, dtype=f32)

    def set(self, raw):
        raw = np.asarray(raw, dtype=f32).reshape(self.numSets, self.numStages, NUM_COEFS)
        if not np.all(check_stage(raw, self.outFormat == OUT_HP)):
            raise ValueError("invalid stage")
        immediate = (not self.coeffsLoaded) or (float(self.smoothingCoeff) >= 1.0)
        if not immediate:
            self.startPar = params_at(self.startPar, self.targetPar, self.progress).astype(f32)
        self.targetPar = raw_to_params(raw)
        self.targetOut = self._map(raw)
        self.targetRaw = raw.copy()
        if immediate:
            self.startPar = self.targetPar.copy()
            self.out = self.targetOut.copy()
            self.progress = 0.0
            self.updateActive = False
        else:
            self.progress = 1.0
            self.updateActive = True
        self.coeffsLoaded = True

    def exec(self):
        """One block. Returns the output [numSets, numStages, 5] float32."""
        if not (self.coeffsLoaded and self.updateActive):
            return self.out
        self.progress = max(self.progress - float(self.smoothingCoeff), 0.0)
        if self.progress > 0.0:
            par = params_at(self.startPar, self.targetPar, self.progress)
            pt = params_to_hp(par) if self.outFormat == OUT_HP else params_to_raw(par)
            self.out = pt.astype(f32)
        else:
            self.out = self.targetOut.copy()
            self.updateActive = False
        return self.out
