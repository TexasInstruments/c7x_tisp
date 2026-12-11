# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np

f32 = np.float32

# Limits of the node (TISP_butterworthFilter.hpp)
MIN_ORDER, MAX_ORDER = 1, 8  # kButterworthMinOrder, kButterworthMaxOrder
MIN_CUTOFF_HZ = 1.0  # kButterworthMinCutoffHz
MAX_CUTOFF_RATIO = 0.49  # kButterworthMaxCutoffRatio
NUM_RAW_COEFS = 5  # coefficients per stage: [b0, b1, b2, a1, a2]

# ButterworthFilterType
LOWPASS, HIGHPASS, ALLPASS = 0, 1, 2

# ButterworthFilterConfig::biquadForm: DSPLIB_biquadForm values (DSPLIB_cascadeBiquad.h) and the node's value 4,
# high precision (kButterworthFormHighPrecision, DSPLIB_cascadeBiquadHighPrecision)
BIQUAD_DF1, BIQUAD_DF2, BIQUAD_TDF2, BIQUAD_HIGH_PRECISION = 1, 2, 3, 4

# DSPLIB_cascadeBiquadCoeffSmoothing constant
MIN_SMOOTHING_COEFF = 1.0e-9


def num_stages(order):
    """Biquad stages of an order: ceil(order / 2)."""
    return (int(order) + 1) // 2


def check_tunable(order, sampleRate, cutoff, filterType, bypassMode):
    """The node's checkTunableParams: True when the tunable parameters are in range. cutoff and sampleRate reach the
    node as float32 and are widened to float64."""
    cutoff = float(f32(cutoff))
    maxCutoff = MAX_CUTOFF_RATIO * float(f32(sampleRate))
    if int(bypassMode) > 1:
        return False
    if int(filterType) > ALLPASS:
        return False
    if (int(filterType) == ALLPASS) and (int(order) % 2 == 0):
        return False
    return (cutoff >= MIN_CUTOFF_HZ) and (cutoff <= maxCutoff)


def check_config(order, sampleRate, biquadForm, smoothingTime):
    """The node's constructor checks of ButterworthFilterConfig: True when the config is valid."""
    sampleRate = float(f32(sampleRate))
    if not (MIN_ORDER <= int(order) <= MAX_ORDER):
        return False
    if not (np.isfinite(sampleRate) and (sampleRate >= MIN_CUTOFF_HZ / MAX_CUTOFF_RATIO)):
        return False
    if not (float(f32(smoothingTime)) >= 0.0):
        return False
    return BIQUAD_DF1 <= int(biquadForm) <= BIQUAD_HIGH_PRECISION


def design(order, cutoff, sampleRate, filterType):
    """The node's butterworthGen() (src/common/TISP_butterworth_gen.hpp) in the same order of operations: the design
    as float32 [ceil(order / 2), 5] of [b0, b1, b2, a1, a2]."""
    order = int(order)
    fc = float(f32(cutoff))
    fs = float(f32(sampleRate))
    numPairs = order // 2
    K = np.tan(np.pi * fc / fs)
    K2 = K * K
    out = np.zeros((num_stages(order), NUM_RAW_COEFS), dtype=f32)

    def tof(v):
        return float(f32(v))

    for stage in range(numPairs):
        c = 2.0 * np.sin(np.pi * float(2 * stage + 1) / (2.0 * float(order)))
        a0 = 1.0 + c * K + K2
        a1q = tof(2.0 * (K2 - 1.0) / a0)
        a2q = tof((1.0 - c * K + K2) / a0)
        if filterType == LOWPASS:
            b0 = 0.25 * (1.0 + a1q + a2q)
            b = (b0, 2.0 * b0, b0)
        elif filterType == HIGHPASS:
            b0 = 0.25 * (1.0 - a1q + a2q)
            b = (b0, -2.0 * b0, b0)
        else:
            b = (a2q, a1q, 1.0)
        out[stage] = [b[0], b[1], b[2], a1q, a2q]

    if order % 2 == 1:
        a1q = tof((K - 1.0) / (K + 1.0))
        if filterType == LOWPASS:
            b0 = 0.5 * (1.0 + a1q)
            b = (b0, b0)
        elif filterType == HIGHPASS:
            b0 = 0.5 * (1.0 - a1q)
            b = (b0, -b0)
        else:
            b = (a1q, 1.0)
        out[numPairs] = [b[0], b[1], 0.0, a1q, 0.0]
    return out


def design_is_stable(raw, needHpPoles):
    """The node's isDesignStable: finite float32 coefficients with the poles of every stage strictly inside the unit
    circle and, for high precision (needHpPoles), the same after Gaa and Gab are rounded to float32."""
    raw = np.asarray(raw, dtype=f32)
    if not np.all(np.isfinite(raw)):
        return False
    for a1, a2 in raw[:, 3:5].astype(np.float64):
        if not ((abs(a2) < 1.0) and (abs(a1) < 1.0 + a2)):
            return False
        if needHpPoles:
            gaa = float(f32(-0.5 * a1))
            gab = float(f32((0.25 * a1) * a1 - a2))
            hpA1, hpA2 = -2.0 * gaa, gaa * gaa - gab
            if not ((abs(hpA2) < 1.0) and (abs(hpA1) < 1.0 + hpA2)):
                return False
    return True


# Model of DSPLIB_cascadeBiquadCoeffSmoothing, the linear ramp in [k, g1, g2, Gaa, r] that the high precision kernel
# embeds and that feeds DSPLIB_cascadeBiquad for the direct forms. Copied from the parametricBiquadCascade model
# (TISP_idat_gen/DSPLIB/TISP_parametricBiquadCascade, from DSPLIB's cascadeBiquadCoeffSmoothing.py at a6b50325),
# bit-exact with the kernel's natural C; the functions work on arrays [..., 5].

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
        raise ValueError("ButterworthFilter: smoothingTime is too long for the block")
    c = f32(1.0 / n)
    if n * float(c) < 1.0:
        c = np.nextafter(c, f32(2.0))
    return c


class ButterworthFilter:
    """Reference model of the TISP ButterworthFilter node: the design of butterworthGen() in float64, rounded to
    float32 and filtered in the biquad form selected by biquadForm, with a bit-exact model of the DSPLIB kernel the
    node runs (natural C order of operations):
        4 (default): DSPLIB_cascadeBiquadHighPrecision, state-space filter, with the embedded
                     DSPLIB_cascadeBiquadCoeffSmoothing ramp (high precision output) when smoothingTime > 0
        1, 2, 3:     DSPLIB_cascadeBiquad in DF1, DF2 or TDF2, fed by DSPLIB_cascadeBiquadCoeffSmoothing (direct-form
                     output) when smoothingTime > 0, or by the design directly when it is 0

    One exec() call filters one frame [num_samples, num_channels] (interleaved); the filter state and the ramp are
    kept in the object. Constructor arguments are named as the node's Config and TunableParams fields; a config or
    a default the node's constructor rejects raises ValueError.
    """

    def __init__(self, *, num_channels, num_samples, in_dtype="float32", order, sampleRate,
                 biquadForm=BIQUAD_HIGH_PRECISION, smoothingTime=10.0, cutoff=1000.0, filterType=LOWPASS, bypassMode=0,
                 **_):
        if np.dtype(in_dtype) != np.float32:
            raise ValueError("ButterworthFilter supports float32 only, got %s" % in_dtype)
        if not check_config(order, sampleRate, biquadForm, smoothingTime):
            raise ValueError("ButterworthFilter: the config is rejected")
        self.numChannels = int(num_channels)
        self.numSamples = int(num_samples)
        self.order = int(order)
        self.numStages = num_stages(order)
        self.sampleRate = float(f32(sampleRate))
        self.biquadForm = int(biquadForm)
        self.smoothingCoeff = calc_smoothing_coeff(f32(smoothingTime), self.sampleRate, self.numSamples)
        self.enableSmoothing = float(f32(smoothingTime)) > 0.0
        self.cutoff = f32(cutoff)
        self.filterType = int(filterType)
        self.bypassMode = int(bypassMode)
        # coefficients the filter reads, [numStages, 5]: [Fb Gaa Gab K Fa] for high precision, [b0 b1 b2 a1 a2] for the
        # direct forms
        coeffShape = (self.numStages, NUM_RAW_COEFS)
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
        if not check_tunable(self.order, self.sampleRate, self.cutoff, self.filterType, self.bypassMode):
            raise ValueError("ButterworthFilter: the default tunable params are rejected")
        if not self._apply(self.cutoff, self.filterType):
            raise ValueError("ButterworthFilter: the default design is not stable in float")

    def set(self, cutoff=None, filterType=None, bypassMode=None):
        """The node's setParams with the given fields (None keeps the field): kBypass for bypassMode alone, kCutoff or
        kFilterType for one knob, kAll otherwise. A new design is checked, designed and loaded into the kernel model,
        which ramps towards it when smoothingTime > 0; switching bypass on clears the filter state. Returns False and
        keeps everything when the node would reject the update."""
        newCutoff = self.cutoff if cutoff is None else f32(cutoff)
        newType = self.filterType if filterType is None else int(filterType)
        newBypass = self.bypassMode if bypassMode is None else int(bypassMode)
        if not check_tunable(self.order, self.sampleRate, newCutoff, newType, newBypass):
            return False
        isBypassOn = (self.bypassMode == 0) and (newBypass != 0)
        if (cutoff is not None) or (filterType is not None):
            if not self._apply(newCutoff, newType):
                return False
        self.bypassMode = newBypass
        if isBypassOn:
            self.reset()
        return True

    def _apply(self, cutoff, filterType):
        """The node's applyTunableParams: designs, rejects an unstable design, hands it to the kernel model."""
        raw = design(self.order, cutoff, self.sampleRate, filterType)
        if not design_is_stable(raw, self.biquadForm == BIQUAD_HIGH_PRECISION):
            return False
        self._set_raw(raw)
        self.cutoff, self.filterType = f32(cutoff), int(filterType)
        return True

    def _map(self, raw):
        """Designed coefficients in the format the filter reads."""
        return convert_stage(raw) if self.biquadForm == BIQUAD_HIGH_PRECISION else np.asarray(raw, dtype=f32)

    def _set_raw(self, raw):
        """DSPLIB_cascadeBiquadHighPrecision_set(), DSPLIB_cascadeBiquadCoeffSmoothing_set(), or for a direct form
        without a ramp the node copying the design into the coefficient buffer."""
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
        for i in range(self.numStages):
            c0, c1, c2, c3, c4 = (self.current[i, c] for c in range(NUM_RAW_COEFS))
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


def reference_sections(order, filterType, cutoff, sampleRate):
    """Independent float64 design from the poles and zeros (analog prototype, pre-warped bilinear transform), not
    from the closed-form biquad expressions of the node: [ceil(order / 2), 5] of [b0, b1, b2, a1, a2] (a0 = 1)."""
    order = int(order)
    k = np.tan(np.pi * float(f32(cutoff)) / float(f32(sampleRate)))  # pre-warped cutoff

    # left half plane poles of the unit-cutoff analog prototype, conjugate pairs first
    idx = np.arange(order)
    proto = np.exp(1j * np.pi * (2 * idx + order + 1) / (2.0 * order))
    pairs = [p for p in proto if p.imag > 1e-12]
    # nearest the negative real axis first, the same stage order as the node (smallest c = highest Q first)
    pairs = sorted(pairs, key=lambda p: abs(np.angle(p) - np.pi))
    real_pole = [p for p in proto if abs(p.imag) <= 1e-12]  # only for odd order, p = -1

    out = []
    for p in pairs + real_pole:
        s = k / p if filterType == HIGHPASS else k * p  # low-pass and all-pass share the poles
        zp = (1.0 + s) / (1.0 - s)  # bilinear transform s = (z - 1) / (z + 1)
        if filterType == LOWPASS:
            zz = -1.0 + 0j
        elif filterType == HIGHPASS:
            zz = 1.0 + 0j
        else:
            zz = 1.0 / zp  # all-pass zero is the reciprocal of the pole

        if abs(zp.imag) > 1e-12:  # conjugate pair -> one biquad
            a = np.array([1.0, -2.0 * zp.real, abs(zp) ** 2])
            b = np.array([1.0, -2.0 * zz.real, abs(zz) ** 2]) if abs(zz.imag) > 1e-12 else np.poly([zz.real, zz.real])
        else:  # real pole -> first-order section stored as a biquad
            a = np.array([1.0, -zp.real, 0.0])
            b = np.array([1.0, -zz.real, 0.0])

        # unit gain at DC for low-pass and all-pass, at Nyquist for high-pass
        zinv = -1.0 if filterType == HIGHPASS else 1.0
        b = b * (np.polyval(a[::-1], zinv) / np.polyval(b[::-1], zinv))
        out.append([b[0], b[1], b[2], a[1], a[2]])
    return np.array(out, dtype=np.float64)


class ButterworthReference:
    """Independent float64 reference of the node for any biquad form: the pole/zero design of reference_sections,
    filtered in float64 (transposed direct form II), with the node's bypass (copy; switching it on clears the state).
    The node's checks (range and float stability of its own design) decide what is rejected. A cutoff or filter type
    change is applied at once with the state kept, so it only matches the node with smoothingTime = 0 and only for a
    form whose state means the same, which is why the tests use ButterworthFilter for those."""

    def __init__(self, *, num_channels, num_samples, order, sampleRate, biquadForm=BIQUAD_HIGH_PRECISION,
                 smoothingTime=10.0, cutoff=1000.0, filterType=LOWPASS, bypassMode=0, **_):
        # the node model raises ValueError for everything the node's constructor rejects
        ButterworthFilter(num_channels=num_channels, num_samples=num_samples, order=order, sampleRate=sampleRate,
                          biquadForm=biquadForm, smoothingTime=smoothingTime, cutoff=cutoff, filterType=filterType,
                          bypassMode=bypassMode)
        self.numChannels = int(num_channels)
        self.numSamples = int(num_samples)
        self.order = int(order)
        self.sampleRate = float(f32(sampleRate))
        self.biquadForm = int(biquadForm)
        self.cutoff, self.filterType, self.bypassMode = f32(cutoff), int(filterType), int(bypassMode)
        self.sections = reference_sections(self.order, self.filterType, self.cutoff, self.sampleRate)
        self.state = np.zeros((len(self.sections), 2, self.numChannels))

    def set(self, cutoff=None, filterType=None, bypassMode=None):
        """As ButterworthFilter.set, with the new design applied at once."""
        newCutoff = self.cutoff if cutoff is None else f32(cutoff)
        newType = self.filterType if filterType is None else int(filterType)
        newBypass = self.bypassMode if bypassMode is None else int(bypassMode)
        if not check_tunable(self.order, self.sampleRate, newCutoff, newType, newBypass):
            return False
        if (cutoff is not None) or (filterType is not None):
            if not design_is_stable(design(self.order, newCutoff, self.sampleRate, newType),
                                    self.biquadForm == BIQUAD_HIGH_PRECISION):
                return False
            self.cutoff, self.filterType = newCutoff, newType
            self.sections = reference_sections(self.order, self.filterType, self.cutoff, self.sampleRate)
        if (self.bypassMode == 0) and (newBypass != 0):
            self.reset()
        self.bypassMode = newBypass
        return True

    def exec(self, x):
        """Filter one frame [num_samples, num_channels] in float64; bypass copies it."""
        x = np.asarray(x, dtype=f32).reshape(self.numSamples, self.numChannels)
        if self.bypassMode:
            return x.copy()
        y = x.astype(np.float64)
        for i, (b0, b1, b2, a1, a2) in enumerate(self.sections):
            s1, s2 = self.state[i]
            for n in range(self.numSamples):
                xin = y[n]
                out = b0 * xin + s1
                s1 = b1 * xin - a1 * out + s2
                s2 = b2 * xin - a2 * out
                y[n] = out
            self.state[i] = [s1, s2]
        return y.astype(f32)

    def reset(self):
        """Clear the filter state, as the node's cleanInternalBuffers()."""
        self.state[:] = 0
