# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np

f32 = np.float32

NUM_RAW_COEFS = 5  # direct-form coefficients per stage: [b0, b1, b2, a1, a2]
NUM_TYPES = 23  # filter types 0..22, ParametricBiquadFilterType in TISP_parametricBiquadCascade.hpp
BUTTERWORTH_Q = 0.70710678118654752440

# Types that read freq, gain and Q (see ParametricBiquadFilterType)
USES_GAIN = (1, 8, 9, 10, 11, 12, 17, 18, 19, 20)
USES_Q = (7, 9, 11, 12, 13, 14, 21, 22)

# ParametricBiquadCascadeConfig::biquadForm: DSPLIB_biquadForm values (DSPLIB_cascadeBiquad.h) and the node's value 4,
# high precision (kParametricBiquadFormHighPrecision, DSPLIB_cascadeBiquadHighPrecision)
BIQUAD_DF1, BIQUAD_DF2, BIQUAD_TDF2, BIQUAD_HIGH_PRECISION = 1, 2, 3, 4
BIQUAD_FORMS = {"DSPLIB_BIQUAD_DF1": BIQUAD_DF1, "DSPLIB_BIQUAD_DF2": BIQUAD_DF2, "DSPLIB_BIQUAD_TDF2": BIQUAD_TDF2,
                "4": BIQUAD_HIGH_PRECISION}

# DSPLIB_cascadeBiquadCoeffSmoothing constant
MIN_SMOOTHING_COEFF = 1.0e-9


def design_stage(filterType, freq, gain, qFactor, sampleRate):
    """One stage as [b0, b1, b2, a1, a2] (a0 = 1) in float64, as the node's designStage().

    freq, gain and Q reach the node as float32 and are widened to float64, so they are rounded to float32 here too.
    2nd order types follow the RBJ Audio EQ Cookbook, 1st order types the prewarped bilinear transform of
    H(s) = (b1s s + b0s) / (a1s s + a0s).
    """
    freq = float(f32(freq))
    gain = float(f32(gain))
    qFactor = float(f32(qFactor))
    b = [1.0, 0.0, 0.0]
    a = [1.0, 0.0, 0.0]
    w0 = 2.0 * np.pi * freq / float(f32(sampleRate))
    cw, sw, k = np.cos(w0), np.sin(w0), np.tan(w0 / 2.0)
    ampl = 10.0 ** (gain / 40.0)  # square root of the linear gain
    linG = ampl * ampl

    def first_order(b1s, b0s, a1s, a0s):
        return [b1s + b0s * k, b0s * k - b1s, 0.0], [a1s + a0s * k, a0s * k - a1s, 0.0]

    def q_of(fixedQ):
        return BUTTERWORTH_Q if fixedQ else qFactor

    t = int(filterType)
    if t == 1:
        b[0] = 10.0 ** (gain / 20.0)
    elif t in (2, 15):
        b, a = first_order(0.0, 1.0, 1.0, 1.0)
    elif t in (4, 16):
        b, a = first_order(1.0, 0.0, 1.0, 1.0)
    elif t == 6:
        b, a = first_order(-1.0, 1.0, 1.0, 1.0)
    elif t == 17:
        b, a = first_order(1.0, linG, 1.0, 1.0)
    elif t == 18:
        b, a = first_order(linG, 1.0, 1.0, 1.0)
    elif t == 19:
        b, a = first_order(1.0, ampl, 1.0, 1.0 / ampl)
    elif t == 20:
        b, a = first_order(ampl, 1.0, 1.0 / ampl, 1.0)
    elif t in (3, 21):
        al = sw / (2.0 * q_of(t == 3))
        b = [(1.0 - cw) / 2.0, 1.0 - cw, (1.0 - cw) / 2.0]
        a = [1.0 + al, -2.0 * cw, 1.0 - al]
    elif t in (5, 22):
        al = sw / (2.0 * q_of(t == 5))
        b = [(1.0 + cw) / 2.0, -(1.0 + cw), (1.0 + cw) / 2.0]
        a = [1.0 + al, -2.0 * cw, 1.0 - al]
    elif t == 7:
        al = sw / (2.0 * qFactor)
        b = [1.0 - al, -2.0 * cw, 1.0 + al]
        a = [1.0 + al, -2.0 * cw, 1.0 - al]
    elif t in (8, 9):
        al = sw / (2.0 * q_of(t == 8))
        s = 2.0 * np.sqrt(ampl) * al
        b = [ampl * ((ampl + 1.0) - (ampl - 1.0) * cw + s), 2.0 * ampl * ((ampl - 1.0) - (ampl + 1.0) * cw),
             ampl * ((ampl + 1.0) - (ampl - 1.0) * cw - s)]
        a = [(ampl + 1.0) + (ampl - 1.0) * cw + s, -2.0 * ((ampl - 1.0) + (ampl + 1.0) * cw),
             (ampl + 1.0) + (ampl - 1.0) * cw - s]
    elif t in (10, 11):
        al = sw / (2.0 * q_of(t == 10))
        s = 2.0 * np.sqrt(ampl) * al
        b = [ampl * ((ampl + 1.0) + (ampl - 1.0) * cw + s), -2.0 * ampl * ((ampl - 1.0) + (ampl + 1.0) * cw),
             ampl * ((ampl + 1.0) + (ampl - 1.0) * cw - s)]
        a = [(ampl + 1.0) - (ampl - 1.0) * cw + s, 2.0 * ((ampl - 1.0) - (ampl + 1.0) * cw),
             (ampl + 1.0) - (ampl - 1.0) * cw - s]
    elif t == 12:
        al = sw / (2.0 * qFactor)
        b = [1.0 + al * ampl, -2.0 * cw, 1.0 - al * ampl]
        a = [1.0 + al / ampl, -2.0 * cw, 1.0 - al / ampl]
    elif t == 13:
        al = sw / (2.0 * qFactor)
        b = [1.0, -2.0 * cw, 1.0]
        a = [1.0 + al, -2.0 * cw, 1.0 - al]
    elif t == 14:
        al = sw / (2.0 * qFactor)
        b = [al, 0.0, -al]
        a = [1.0 + al, -2.0 * cw, 1.0 - al]
    return np.array([b[0] / a[0], b[1] / a[0], b[2] / a[0], a[1] / a[0], a[2] / a[0]], dtype=np.float64)


def check_stage(filterType, freq, gain, qFactor, sampleRate):
    """The node's checkTunableParams for one stage: True when the knobs the type reads are in range."""
    t = int(filterType)
    freq, gain, qFactor = float(f32(freq)), float(f32(gain)), float(f32(qFactor))
    if (t < 0) or (t >= NUM_TYPES):
        return False
    if (t >= 2) and not (0.0 < freq < float(f32(sampleRate)) / 2.0):
        return False
    if (t in USES_GAIN) and not np.isfinite(gain):
        return False
    if (t in USES_Q) and not (qFactor > 0.0):
        return False
    return True


def raw_is_stable(raw, needHpPoles):
    """The node's isStageStable for one stage: finite float32 b, a with both poles strictly inside the unit circle
    and, for high precision (needHpPoles), the same after Gaa and Gab are rounded to float32."""
    raw = np.asarray(raw, dtype=f32)
    if not np.all(np.isfinite(raw)):
        return False
    a1, a2 = float(raw[3]), float(raw[4])
    if not ((abs(a2) < 1.0) and (abs(a1) < 1.0 + a2)):
        return False
    if not needHpPoles:
        return True
    hp = convert_stage(raw)
    gaa = float(hp[1])
    a1, a2 = -2.0 * gaa, gaa * gaa - float(hp[2])
    return (abs(a2) < 1.0) and (abs(a1) < 1.0 + a2)


# Model of DSPLIB_cascadeBiquadCoeffSmoothing, the linear ramp in [k, g1, g2, Gaa, r] that the high precision kernel
# embeds and that feeds DSPLIB_cascadeBiquad for the direct forms. The functions below are copied from DSPLIB's
# test/DSPLIB_idat_gen/DSPLIB_cascadeBiquadCoeffSmoothing/cascadeBiquadCoeffSmoothing.py (a6b50325), bit-exact with
# the kernel's natural C; they work on arrays [..., 5].

def _cols(x):
    x = np.asarray(x, dtype=np.float64)
    return [x[..., i] for i in range(NUM_RAW_COEFS)]


def convert_stage(raw):
    """Raw [b0, b1, b2, a1, a2] to HP [Fb, Gaa, Gab, K, Fa]: fp64, rounded once (same as the CBHP model)."""
    b0, b1, b2, a1, a2 = _cols(np.asarray(raw, dtype=f32))
    fb = (((0.5 * a1) * a1) * b0 - (0.5 * a1) * b1) + (b2 - a2 * b0)
    gaa = -0.5 * a1
    gab = (0.25 * a1) * a1 - a2
    fa = b1 - a1 * b0
    return np.stack([fb, gaa, gab, b0, fa], axis=-1).astype(f32)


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
    if not (n <= 1.0 / float(f32(MIN_SMOOTHING_COEFF))):
        raise ValueError("ParametricBiquadCascade: smoothingTime is too long for the block")
    c = f32(1.0 / n)
    if n * float(c) < 1.0:
        c = np.nextafter(c, f32(2.0))
    return c


class ParametricBiquadCascade:
    """Reference model of the TISP ParametricBiquadCascade node: every stage designed from (type, freq, gain, Q) in
    float64, rounded to float32 and filtered in the biquad form selected by biquadForm, with a bit-exact model of the
    DSPLIB kernel the node runs (natural C order of operations):
        4 (default): DSPLIB_cascadeBiquadHighPrecision, state-space filter, with the embedded
                     DSPLIB_cascadeBiquadCoeffSmoothing ramp (high precision output) when smoothingTime > 0
        1, 2, 3:     DSPLIB_cascadeBiquad in DF1, DF2 or TDF2, fed by DSPLIB_cascadeBiquadCoeffSmoothing (direct-form
                     output) when smoothingTime > 0, or by the designed coefficients directly when it is 0

    One exec() call filters one frame [num_samples, num_channels] (interleaved); the filter state and the ramp are
    kept in the object. Constructor arguments are named as the node's Config and TunableParams fields. pFilterType,
    pFreq, pGain and pQ are [numSets, numStages] (or [numStages] when the design is shared), numSets being
    num_channels when enableNChCoeffs, else 1.
    """

    def __init__(self, *, num_channels, num_samples, in_dtype="float32", numStages, biquadForm=BIQUAD_HIGH_PRECISION,
                 enableNChCoeffs=0, sampleRate=48000.0, smoothingTime=10.0, pFilterType, pFreq, pGain, pQ,
                 bypassMode=0, **_):
        if np.dtype(in_dtype) != np.float32:
            raise ValueError("ParametricBiquadCascade supports float32 only, got %s" % in_dtype)
        self.numChannels = int(num_channels)
        self.numSamples = int(num_samples)
        self.numStages = int(numStages)
        self.biquadForm = int(biquadForm)
        if self.biquadForm not in (BIQUAD_DF1, BIQUAD_DF2, BIQUAD_TDF2, BIQUAD_HIGH_PRECISION):
            raise ValueError("ParametricBiquadCascade: biquadForm is out of range")
        self.enableNChCoeffs = int(bool(enableNChCoeffs))
        self.numSets = self.numChannels if self.enableNChCoeffs else 1
        self.sampleRate = float(sampleRate)
        if not (float(smoothingTime) >= 0.0):
            raise ValueError("ParametricBiquadCascade: smoothingTime is out of range")
        self.smoothingCoeff = calc_smoothing_coeff(smoothingTime, sampleRate, self.numSamples)
        self.enableSmoothing = float(smoothingTime) > 0.0
        self.bypassMode = int(bypassMode)
        shape = (self.numSets, self.numStages)
        self.filterType = np.zeros(shape, dtype=np.int32)
        self.freq = np.full(shape, 1000.0, dtype=f32)
        self.gain = np.zeros(shape, dtype=f32)
        self.q = np.full(shape, f32(BUTTERWORTH_Q), dtype=f32)
        # coefficients the filter reads, [numSets, numStages, 5]: [Fb Gaa Gab K Fa] for high precision, [b0 b1 b2 a1 a2]
        # for the direct forms
        coeffShape = (self.numSets, self.numStages, NUM_RAW_COEFS)
        self.current = np.zeros(coeffShape, dtype=f32)
        # ramp state of DSPLIB_cascadeBiquadCoeffSmoothing after init(): nothing loaded, no ramp
        self.startPar = np.zeros(coeffShape, dtype=f32)
        self.targetPar = np.zeros(coeffShape, dtype=f32)
        self.targetOut = np.zeros(coeffShape, dtype=f32)
        self.progress = 0.0
        self.updateActive = False
        self.coeffsLoaded = False
        # filter state, [numStages, rows, numChannels]: [Sa, Sb] (high precision), [xd1, xd2, yd1, yd2] (DF1),
        # [wd1, wd2] (DF2, TDF2)
        self.state = np.zeros((self.numStages, 4 if self.biquadForm == BIQUAD_DF1 else 2, self.numChannels), dtype=f32)
        if not self.set(pFilterType=pFilterType, pFreq=pFreq, pGain=pGain, pQ=pQ):
            raise ValueError("ParametricBiquadCascade: the default design is rejected")

    def _shaped(self, value, dtype):
        return np.broadcast_to(np.asarray(value, dtype=dtype).reshape(-1, self.numStages),
                               (self.numSets, self.numStages)).copy()

    def set(self, pFilterType=None, pFreq=None, pGain=None, pQ=None, bypassMode=None):
        """The node's setParams with the given fields (None keeps the field): checks every stage, designs it and
        loads the design into the kernel model. The first call loads it at once; later calls ramp towards it when
        smoothingTime > 0. Returns False and keeps the old design when the node would reject the update.
        bypassMode alone is kBypass (no new design); switching bypass on clears the filter state."""
        if bypassMode is not None and int(bypassMode) > 1:
            return False
        if bypassMode is not None and all(v is None for v in (pFilterType, pFreq, pGain, pQ)):
            self._set_bypass(int(bypassMode))
            return True
        filterType = self.filterType if pFilterType is None else self._shaped(pFilterType, np.int32)
        freq = self.freq if pFreq is None else self._shaped(pFreq, f32)
        gain = self.gain if pGain is None else self._shaped(pGain, f32)
        q = self.q if pQ is None else self._shaped(pQ, f32)
        raw = np.zeros((self.numSets, self.numStages, NUM_RAW_COEFS), dtype=f32)
        for s in range(self.numSets):
            for i in range(self.numStages):
                if not check_stage(filterType[s, i], freq[s, i], gain[s, i], q[s, i], self.sampleRate):
                    return False
                raw[s, i] = design_stage(filterType[s, i], freq[s, i], gain[s, i], q[s, i], self.sampleRate)
                if not raw_is_stable(raw[s, i], self.biquadForm == BIQUAD_HIGH_PRECISION):
                    return False
        self._set_raw(raw)
        self.filterType, self.freq, self.gain, self.q = filterType, freq, gain, q
        if bypassMode is not None:
            self._set_bypass(int(bypassMode))
        return True

    def _set_bypass(self, bypassMode):
        """The node's bypass switch: switching it on clears the filter state, as the node's cleanInternalBuffers()."""
        if (self.bypassMode == 0) and (bypassMode != 0):
            self.reset()
        self.bypassMode = bypassMode

    def _map(self, raw):
        """Designed coefficients in the format the filter reads."""
        return convert_stage(raw) if self.biquadForm == BIQUAD_HIGH_PRECISION else np.asarray(raw, dtype=f32)

    def _set_raw(self, raw):
        """DSPLIB_cascadeBiquadHighPrecision_set(), DSPLIB_cascadeBiquadCoeffSmoothing_set(), or for a direct form
        without a ramp the node writing the coefficients itself."""
        if not self.enableSmoothing:
            self.current = self._map(raw)
            return
        immediate = (not self.coeffsLoaded) or (float(self.smoothingCoeff) >= 1.0)
        if not immediate:
            self.startPar = params_at(self.startPar, self.targetPar, self.progress).astype(f32)
        self.targetPar = raw_to_params(raw)
        self.targetOut = self._map(raw)
        if immediate:
            self.startPar = self.targetPar.copy()
            self.current = self.targetOut.copy()
            self.progress = 0.0
            self.updateActive = False
        else:
            self.progress = 1.0
            self.updateActive = True
        self.coeffsLoaded = True

    def _ramp_step(self):
        """One ramp step: DSPLIB_cascadeBiquadCoeffSmoothing_exec(), which does nothing when no ramp runs."""
        if not (self.coeffsLoaded and self.updateActive):
            return
        self.progress = max(self.progress - float(self.smoothingCoeff), 0.0)
        if self.progress > 0.0:
            par = params_at(self.startPar, self.targetPar, self.progress)
            pt = params_to_hp(par) if self.biquadForm == BIQUAD_HIGH_PRECISION else params_to_raw(par)
            self.current = pt.astype(f32)
        else:
            self.current = self.targetOut.copy()
            self.updateActive = False

    def exec(self, x):
        """Filter one frame [num_samples, num_channels]; bypass copies it without touching the filter."""
        x = np.asarray(x, dtype=f32).reshape(self.numSamples, self.numChannels)
        if self.bypassMode:
            return x.copy()
        out = x.copy()
        self._ramp_step()
        cols = np.arange(self.numChannels) if self.enableNChCoeffs else np.zeros(self.numChannels, dtype=int)
        for i in range(self.numStages):
            c0, c1, c2, c3, c4 = (self.current[cols, i, c] for c in range(NUM_RAW_COEFS))
            st = [self.state[i, r].copy() for r in range(self.state.shape[1])]
            for n in range(self.numSamples):
                inp = out[n].copy()
                if self.biquadForm == BIQUAD_HIGH_PRECISION:
                    # [Fb Gaa Gab K Fa], DSPLIB_cascadeBiquadHighPrecision_exec_cn
                    sa, sb = st
                    out[n] = (c3 * inp) + sa
                    st = [((c4 * inp) + sb) + (c1 * sa), ((c0 * inp) + (c2 * sa)) + (c1 * sb)]
                elif self.biquadForm == BIQUAD_DF1:
                    # [b0 b1 b2 a1 a2], DSPLIB_cascadeBiquad_cn.cpp DF1
                    xd1, xd2, yd1, yd2 = st
                    y = ((((c0 * inp) + (c1 * xd1)) + (c2 * xd2)) - (c3 * yd1)) - (c4 * yd2)
                    out[n] = y
                    st = [inp, xd1, y, yd1]
                elif self.biquadForm == BIQUAD_DF2:
                    # DSPLIB_cascadeBiquad_cn.cpp DF2
                    wd1, wd2 = st
                    wd0 = (inp - (c3 * wd1)) - (c4 * wd2)
                    out[n] = ((c0 * wd0) + (c1 * wd1)) + (c2 * wd2)
                    st = [wd0, wd1]
                else:
                    # DSPLIB_cascadeBiquad_cn.cpp TDF2
                    wd1, wd2 = st
                    y = wd1 + (c0 * inp)
                    out[n] = y
                    st = [(wd2 + (c1 * inp)) - (c3 * y), (c2 * inp) - (c4 * y)]
            for r in range(self.state.shape[1]):
                self.state[i, r] = st[r]
        return out

    def reset(self):
        """Clear the filter state, as the node's cleanInternalBuffers()."""
        self.state[:] = 0

    # Ranges of a RANDOM knob: every draw is a design the node accepts
    RANDOM_FREQ_MIN = 20.0  # Hz
    RANDOM_FREQ_MAX_FRACTION = 0.45  # of sampleRate
    RANDOM_GAIN_RANGE = 12.0  # dB, uniform in [-RANGE, RANGE]
    RANDOM_Q_MIN = 0.5
    RANDOM_Q_MAX = 4.0
    KNOB_NAMES = ("FilterType", "Freq", "Gain", "Q")
    KNOB_COLUMNS = ("filterType", "freq", "gain", "Q")  # CSV columns of the knobs, in KNOB_NAMES order
    PARAM_UPDATE_KEYS = ("type", "freq", "gain", "q")  # knob names in the CSV column paramUpdate, in KNOB_NAMES order

    @staticmethod
    def random_knob(name, shape, sampleRate):
        """RANDOM values for one knob: type uniform in 0..22, freq log-uniform between 20 Hz and 0.45 fs, gain uniform
        in [-12, 12] dB, Q log-uniform in [0.5, 4]."""
        cls = ParametricBiquadCascade
        if name == "FilterType":
            return np.random.randint(0, NUM_TYPES, size=shape).astype(np.int32)
        if name == "Freq":
            logMin, logMax = np.log(cls.RANDOM_FREQ_MIN), np.log(cls.RANDOM_FREQ_MAX_FRACTION * sampleRate)
            return np.exp(np.random.uniform(logMin, logMax, size=shape)).astype(f32)
        if name == "Gain":
            return np.random.uniform(-cls.RANDOM_GAIN_RANGE, cls.RANDOM_GAIN_RANGE, size=shape).astype(f32)
        if name == "Q":
            logMin, logMax = np.log(cls.RANDOM_Q_MIN), np.log(cls.RANDOM_Q_MAX)
            return np.exp(np.random.uniform(logMin, logMax, size=shape)).astype(f32)
        raise ValueError(name)

    @staticmethod
    def knob_from_cell(text, name, numSets, numStages, sampleRate):
        """One CSV knob cell as an array [numSets, numStages].

        Args:
            text (str): "RANDOM"; one value for every stage; numStages values separated by ';' (one per stage, the
                        same for every set); or numSets x numStages values, [set][stage], where '|' may separate the
                        sets for readability (e.g. "12;10|5;13")
            name (str): FilterType, Freq, Gain or Q
            numSets (int): Number of designs per stage
            numStages (int): Number of stages
            sampleRate (float): Sample rate in Hz, for RANDOM freq
        """
        shape = (numSets, numStages)
        dtype = np.int32 if name == "FilterType" else f32
        if text.strip().upper() == "RANDOM":
            return ParametricBiquadCascade.random_knob(name, shape, sampleRate)
        values = [float(v) for v in text.replace("|", ";").split(";")]
        if len(values) == 1:
            values = values * numStages
        if len(values) == numStages:
            return np.tile(np.array(values), (numSets, 1)).astype(dtype)
        if len(values) == numSets * numStages:
            return np.array(values).reshape(shape).astype(dtype)
        raise ValueError("%s: %d values for %d sets x %d stages" % (name, len(values), numSets, numStages))

    @staticmethod
    def knobs_from_row(row, numSets, numStages, sampleRate):
        """The knobs the node is built with, from the CSV columns filterType, freq, gain and Q.

        RANDOM cells draw from np.random in the order filterType, freq, gain, Q, so a seeded generator gives the same
        design on every run.

        Returns:
            tuple: (filter type int32, freq, gain, Q float32), each [numSets, numStages]
        """
        cls = ParametricBiquadCascade
        return tuple(cls.knob_from_cell(str(row[column]).strip(), name, numSets, numStages, sampleRate)
                     for name, column in zip(cls.KNOB_NAMES, cls.KNOB_COLUMNS))

    @staticmethod
    def param_update_cells(text):
        """The knobs the user turns, from the CSV column paramUpdate.

        Args:
            text (str): "none"; "all=RANDOM" (every knob); or one or more "<knob>=<cell>" separated by spaces, where
                        knob is type, freq, gain or q and cell has the format of the knob columns
                        (e.g. "gain=0;-6;-4" or "type=12 gain=9 q=2"), or bypass with the new bypassMode 0 or 1
                        (e.g. "bypass=1", "bypass=0 gain=3")

        Returns:
            dict: knob name (KNOB_NAMES) -> cell text, for the knobs turned, and "Bypass" -> int when bypass is set
        """
        cls = ParametricBiquadCascade
        cells = {}
        if text.strip().lower() == "none":
            return cells
        for item in text.split():
            key, sep, cell = item.partition("=")
            key = key.lower()
            if (sep != "=") or (cell == ""):
                raise ValueError("paramUpdate %r: expected <knob>=<value>" % text)
            if key == "bypass":
                cells["Bypass"] = int(cell)
            elif key == "all":
                for name in cls.KNOB_NAMES:
                    cells[name] = cell
            elif key in cls.PARAM_UPDATE_KEYS:
                cells[cls.KNOB_NAMES[cls.PARAM_UPDATE_KEYS.index(key)]] = cell
            else:
                raise ValueError("paramUpdate %r: unknown knob %r" % (text, key))
        return cells

    @staticmethod
    def knobs_after_update(cells, design, numSets, numStages, sampleRate):
        """The knobs after the user turns the knobs of cells (from param_update_cells); the others keep design.

        RANDOM cells draw from np.random in the order type, freq, gain, Q, whatever their order in paramUpdate.

        Returns:
            tuple: (filter type int32, freq, gain, Q float32), each [numSets, numStages], and the list of knob names
                   turned, in KNOB_NAMES order
        """
        knobs, moved = [], []
        for k, name in enumerate(ParametricBiquadCascade.KNOB_NAMES):
            if name in cells:
                knobs.append(ParametricBiquadCascade.knob_from_cell(cells[name], name, numSets, numStages, sampleRate))
                moved.append(name)
            else:
                knobs.append(design[k].copy())
        return tuple(knobs), moved

    @staticmethod
    def generate_sine_inputs(numSamples, numChannels, amplitude, frequency, sampleRate):
        """A sine of the given amplitude and frequency (Hz) on every channel, continuous across blocks,
        [numSamples, numChannels]."""
        t = np.arange(numSamples) / float(sampleRate)
        sine = float(amplitude) * np.sin(2.0 * np.pi * float(frequency) * t)
        return np.repeat(sine[:, None], numChannels, axis=1).astype(f32)

    @staticmethod
    def generate_inputs(numBlocks, dataSize, numChannels):
        """SDK test signal: white noise in [-1, 1), [numBlocks * dataSize, numChannels]."""
        return np.random.uniform(low=-1.0, high=1.0, size=(numBlocks * dataSize, numChannels)).astype(f32)
