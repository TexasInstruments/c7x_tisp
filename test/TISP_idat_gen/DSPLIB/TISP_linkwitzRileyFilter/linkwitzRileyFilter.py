# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import os
import sys

import numpy as np

# Reuse the Butterworth design, as the node does
sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "TISP_butterworthFilter"))
import butterworthFilter as bw  # noqa: E402

f32 = np.float32

# Limits of the node (TISP_linkwitzRileyFilter.hpp)
ORDERS = (2, 4, 6, 8, 10)  # LR order M; the Butterworth order is M / 2
MIN_CUTOFF_HZ = bw.MIN_CUTOFF_HZ
MAX_CUTOFF_RATIO = bw.MAX_CUTOFF_RATIO
NUM_RAW_COEFS = bw.NUM_RAW_COEFS

# LinkwitzRileyFilterType
LOWPASS, HIGHPASS, ALLPASS = bw.LOWPASS, bw.HIGHPASS, bw.ALLPASS

BIQUAD_DF1, BIQUAD_DF2, BIQUAD_TDF2, BIQUAD_HIGH_PRECISION = (bw.BIQUAD_DF1, bw.BIQUAD_DF2, bw.BIQUAD_TDF2,
                                                              bw.BIQUAD_HIGH_PRECISION)

IDENTITY_STAGE = (1.0, 0.0, 0.0, 0.0, 0.0)


def num_stages(order):
    """Kernel stages of an LR order M: 2 * ceil((M / 2) / 2), the Butterworth stages twice."""
    return 2 * bw.num_stages(int(order) // 2)


def check_tunable(sampleRate, cutoff, filterType, bypassMode):
    """The node's checkTunableParams: True when the tunable parameters are in range."""
    cutoff = float(f32(cutoff))
    maxCutoff = MAX_CUTOFF_RATIO * float(f32(sampleRate))
    if int(bypassMode) > 1:
        return False
    if int(filterType) > ALLPASS:
        return False
    return (cutoff >= MIN_CUTOFF_HZ) and (cutoff <= maxCutoff)


def check_config(order, sampleRate, biquadForm, smoothingTime):
    """The node's constructor checks of LinkwitzRileyFilterConfig: True when the config is valid."""
    sampleRate = float(f32(sampleRate))
    if int(order) not in ORDERS:
        return False
    if not (np.isfinite(sampleRate) and (sampleRate >= MIN_CUTOFF_HZ / MAX_CUTOFF_RATIO)):
        return False
    if not (float(f32(smoothingTime)) >= 0.0):
        return False
    return BIQUAD_DF1 <= int(biquadForm) <= BIQUAD_HIGH_PRECISION


def design(order, cutoff, sampleRate, filterType):
    """LR design as float32 [num_stages(order), 5]: LP/HP is the Butterworth design twice, AP is it once plus
    identity stages."""
    half = bw.design(int(order) // 2, cutoff, sampleRate, filterType)
    if int(filterType) == ALLPASS:
        second = np.tile(np.asarray(IDENTITY_STAGE, dtype=f32), (half.shape[0], 1))
    else:
        second = half
    return np.vstack([half, second]).astype(f32)


class LinkwitzRileyFilter:
    """Bit-exact model of the TISP LinkwitzRileyFilter node for biquadForm 1 to 4. exec() filters one frame;
    an invalid config raises ValueError."""

    def __init__(self, *, num_channels, num_samples, in_dtype="float32", order, sampleRate,
                 biquadForm=BIQUAD_HIGH_PRECISION, smoothingTime=10.0, cutoff=1000.0, filterType=LOWPASS, bypassMode=0,
                 **_):
        if np.dtype(in_dtype) != np.float32:
            raise ValueError("LinkwitzRileyFilter supports float32 only, got %s" % in_dtype)
        if not check_config(order, sampleRate, biquadForm, smoothingTime):
            raise ValueError("LinkwitzRileyFilter: the config is rejected")
        self.numChannels = int(num_channels)
        self.numSamples = int(num_samples)
        self.order = int(order)
        self.numStages = num_stages(order)
        self.sampleRate = float(f32(sampleRate))
        self.biquadForm = int(biquadForm)
        self.smoothingCoeff = bw.calc_smoothing_coeff(f32(smoothingTime), self.sampleRate, self.numSamples)
        self.enableSmoothing = float(f32(smoothingTime)) > 0.0
        self.cutoff = f32(cutoff)
        self.filterType = int(filterType)
        self.bypassMode = int(bypassMode)
        # coefficients the filter reads, [numStages, 5]
        coeffShape = (self.numStages, NUM_RAW_COEFS)
        self.current = np.zeros(coeffShape, dtype=f32)
        # ramp state
        self.startPar = np.zeros(coeffShape, dtype=f32)
        self.targetPar = np.zeros(coeffShape, dtype=f32)
        self.targetOut = np.zeros(coeffShape, dtype=f32)
        self.progress = 0.0
        self.updateActive = False
        self.coeffsLoaded = False
        # filter state, [numStages, rows, numChannels]
        self.state = np.zeros((self.numStages, 4 if self.biquadForm == BIQUAD_DF1 else 2, self.numChannels), dtype=f32)
        if not check_tunable(self.sampleRate, self.cutoff, self.filterType, self.bypassMode):
            raise ValueError("LinkwitzRileyFilter: the default tunable params are rejected")
        if not self._apply(self.cutoff, self.filterType):
            raise ValueError("LinkwitzRileyFilter: the default design is not stable in float")

    def set(self, cutoff=None, filterType=None, bypassMode=None):
        """The node's setParams (None keeps the field); returns False when the node would reject it."""
        newCutoff = self.cutoff if cutoff is None else f32(cutoff)
        newType = self.filterType if filterType is None else int(filterType)
        newBypass = self.bypassMode if bypassMode is None else int(bypassMode)
        if not check_tunable(self.sampleRate, newCutoff, newType, newBypass):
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
        if not bw.design_is_stable(raw, self.biquadForm == BIQUAD_HIGH_PRECISION):
            return False
        self._set_raw(raw)
        self.cutoff, self.filterType = f32(cutoff), int(filterType)
        return True

    def _map(self, raw):
        """Designed coefficients in the format the filter reads."""
        return bw.convert_stage(raw) if self.biquadForm == BIQUAD_HIGH_PRECISION else np.asarray(raw, dtype=f32)

    def _set_raw(self, raw):
        """Loads new coefficients, through the ramp when smoothing is on."""
        if not self.enableSmoothing:
            self.current = self._map(raw)
            return
        immediate = (not self.coeffsLoaded) or (float(self.smoothingCoeff) >= 1.0)
        if not immediate:
            self.startPar = bw.params_at(self.startPar, self.targetPar, self.progress).astype(f32)
        self.targetPar = bw.raw_to_params(raw)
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
            par = bw.params_at(self.startPar, self.targetPar, self.progress)
            pt = bw.params_to_hp(par) if self.biquadForm == BIQUAD_HIGH_PRECISION else bw.params_to_raw(par)
            self.current = pt.astype(f32)
        else:
            self.current = self.targetOut.copy()
            self.updateActive = False

    def exec(self, x):
        """Filter one frame [num_samples, num_channels] through the numStages LR stages; bypass copies it."""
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
    """Independent float64 LR design from the Butterworth poles and zeros: the low-pass or high-pass sections twice,
    the all-pass sections once (the LR all-pass has the phase of the LR low-pass, -2 arg D(jw))."""
    half = bw.reference_sections(int(order) // 2, filterType, cutoff, sampleRate)
    return half if int(filterType) == ALLPASS else np.vstack([half, half])


class LinkwitzRileyReference:
    """Independent float64 reference of the node for any biquad form (reference_sections filtered in float64), with
    the node's checks and bypass. A cutoff or type change is applied at once, so the tests use LinkwitzRileyFilter
    for those."""

    def __init__(self, *, num_channels, num_samples, order, sampleRate, biquadForm=BIQUAD_HIGH_PRECISION,
                 smoothingTime=10.0, cutoff=1000.0, filterType=LOWPASS, bypassMode=0, **_):
        LinkwitzRileyFilter(num_channels=num_channels, num_samples=num_samples, order=order, sampleRate=sampleRate,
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
        """As LinkwitzRileyFilter.set, with the new design applied at once."""
        newCutoff = self.cutoff if cutoff is None else f32(cutoff)
        newType = self.filterType if filterType is None else int(filterType)
        newBypass = self.bypassMode if bypassMode is None else int(bypassMode)
        if not check_tunable(self.sampleRate, newCutoff, newType, newBypass):
            return False
        if (cutoff is not None) or (filterType is not None):
            if not bw.design_is_stable(design(self.order, newCutoff, self.sampleRate, newType),
                                       self.biquadForm == BIQUAD_HIGH_PRECISION):
                return False
            self.cutoff, self.filterType = newCutoff, newType
            self.sections = reference_sections(self.order, self.filterType, self.cutoff, self.sampleRate)
        if (self.bypassMode == 0) and (newBypass != 0):
            self.reset()
        self.bypassMode = newBypass
        return True

    def exec(self, x):
        """Filter one frame [num_samples, num_channels] in float64 (transposed direct form II); bypass copies it."""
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
