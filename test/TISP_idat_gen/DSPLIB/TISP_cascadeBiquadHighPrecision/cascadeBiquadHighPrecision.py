# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import os
import sys

import numpy as np

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import cascadeBiquadCoeffSmoothing as cbcs  # noqa: E402

f32 = np.float32

NUM_COEFS = 5  # high precision coefficients per stage: [Fb, Gaa, Gab, K, Fa]
NUM_RAW_COEFS = 5  # direct-form coefficients per stage: [b0, b1, b2, a1, a2]
NUM_STATE_VARS = 2  # state variables per stage: [Sa, Sb]

IDX_FB, IDX_GAA, IDX_GAB, IDX_K, IDX_FA = range(NUM_COEFS)

IDENTITY_RAW = np.array([1.0, 0.0, 0.0, 0.0, 0.0], dtype=f32)


def convert_stage(raw):
    """Map one stage of [b0, b1, b2, a1, a2] to [Fb, Gaa, Gab, K, Fa].

    Mirrors DSPLIB_cascadeBiquadHighPrecision_convertStage() operation for operation: the
    float32 inputs are widened to float64, every expression is evaluated in float64 and
    the results are rounded once to float32, so that the reference matches the C kernel
    bit-exactly.
    """
    b0, b1, b2, a1, a2 = (float(f32(v)) for v in raw)

    fb = ((((0.5 * a1) * a1) * b0) - ((0.5 * a1) * b1)) + (b2 - (a2 * b0))
    gaa = -0.5 * a1
    gab = ((0.25 * a1) * a1) - a2
    k = b0
    fa = b1 - (a1 * b0)

    return np.array([fb, gaa, gab, k, fa], dtype=np.float64).astype(f32)


def convert_stage_fp64(raw):
    """Double precision mapping without the final rounding, used for cross-checks only."""
    b0, b1, b2, a1, a2 = (float(v) for v in raw)
    fb = a1 * a1 * b0 / 2.0 - a1 * b1 / 2.0 + b2 - a2 * b0
    return np.array([fb, -a1 / 2.0, a1 * a1 / 4.0 - a2, b0, b1 - a1 * b0])


class DSPLIB_cascadeBiquadHighPrecision:
    """Bit-exact float32 model of the DSPLIB_cascadeBiquadHighPrecision kernel.

    Data layout (all arrays are numpy float32):
        input/output : [numSamples, numChannels]
        state        : [numStages, 2, numChannels]  ([Sa, Sb])
        current      : high precision [numSets, numStages, 5] used by the filter

    With enableSmoothing the coefficients come from the model of DSPLIB_cascadeBiquadCoeffSmoothing with
    the high precision output, as the kernel embeds that kernel.
    """

    def __init__(self, numStages, numChannels, enableNChCoeffs, enableSmoothing, smoothingCoeff):
        self.numStages = numStages
        self.numChannels = numChannels
        self.enableNChCoeffs = enableNChCoeffs
        self.numSets = numChannels if enableNChCoeffs else 1
        self.enableSmoothing = enableSmoothing
        self.smoother = (
            cbcs.DSPLIB_cascadeBiquadCoeffSmoothing(
                numStages, numChannels, enableNChCoeffs, cbcs.OUT_HP, smoothingCoeff
            )
            if enableSmoothing
            else None
        )

        # state of the handle after DSPLIB_cascadeBiquadHighPrecision_init()
        self.current = np.zeros((self.numSets, numStages, NUM_COEFS), dtype=f32)
        self.coeffsLoaded = False
        # double precision high precision coefficients of the current block, for exec64: the direct-form
        # coefficients mapped in float64, or during a ramp the point of the smoothing model in float64
        self.current64 = np.zeros((self.numSets, numStages, NUM_COEFS), dtype=np.float64)

        self.state = np.zeros((numStages, NUM_STATE_VARS, numChannels), dtype=f32)

        # double precision shadow of the filter: same coefficient schedule, but evaluated in
        # float64 from the raw coefficients (see exec64)
        self.state64 = np.zeros((numStages, NUM_STATE_VARS, numChannels), dtype=np.float64)

    def set_coeffs(self, rawCoeffs):
        """Mirror of DSPLIB_cascadeBiquadHighPrecision_set()."""
        rawCoeffs = np.asarray(rawCoeffs, dtype=f32).reshape(self.numSets, self.numStages, NUM_RAW_COEFS)
        if self.smoother is not None:
            self.smoother.set(rawCoeffs)
            self.current = self.smoother.out.copy()
            self._track_raw()
        else:
            self.current = cbcs.convert_stage(rawCoeffs)
            self._map64(rawCoeffs)
        self.coeffsLoaded = True

    def _map64(self, raw):
        for setIdx in range(self.numSets):
            for stageIdx in range(self.numStages):
                self.current64[setIdx, stageIdx] = convert_stage_fp64(raw[setIdx, stageIdx])

    def _track_raw(self):
        """Double precision coefficients of the point the smoothing model is at, for exec64: the point on the ramp
        in float64, without the rounding to float32 of the kernel, or the raw target once the ramp ended."""
        sm = self.smoother
        if sm.updateActive and sm.progress > 0.0:
            par = cbcs.params_at(sm.startPar, sm.targetPar, sm.progress)
            self.current64 = cbcs.params_to_hp(par)
        else:
            self._map64(sm.targetRaw)

    def exec(self, block):
        """Mirror of DSPLIB_cascadeBiquadHighPrecision_exec_cn() for one block.

        Args:
            block: float32 array [dataSize, numChannels]

        Returns:
            float32 array [dataSize, numChannels]
        """
        out = np.array(block, dtype=f32, copy=True)
        if not self.coeffsLoaded:
            return out

        if self.smoother is not None:
            self.smoother.exec()
            self.current = self.smoother.out.copy()
            self._track_raw()

        for chIdx in range(self.numChannels):
            setIdx = chIdx if self.enableNChCoeffs else 0
            x = out[:, chIdx]
            for stageIdx in range(self.numStages):
                fb, gaa, gab, k, fa = self.current[setIdx, stageIdx]
                sa = self.state[stageIdx, 0, chIdx]
                sb = self.state[stageIdx, 1, chIdx]
                y = np.empty_like(x)
                for sampleIdx in range(x.shape[0]):
                    inp = x[sampleIdx]
                    y[sampleIdx] = (k * inp) + sa
                    saNext = ((fa * inp) + sb) + (gaa * sa)
                    sb = ((fb * inp) + (gab * sa)) + (gaa * sb)
                    sa = saNext
                self.state[stageIdx, 0, chIdx] = sa
                self.state[stageIdx, 1, chIdx] = sb
                x = y
            out[:, chIdx] = x
        return out

    def exec64(self, block):
        """Double precision shadow of exec(), to be called right after it for the same block.

        Reads the coefficient schedule of the float32 model (current64 after its ramp step)
        and evaluates every stage in float64 with the state-space mapping evaluated in float64.
        It gives the accuracy reference of the kernel, since float32 rounding is the only
        difference to it.

        Args:
            block: float32 array [dataSize, numChannels]

        Returns:
            float64 array [dataSize, numChannels]
        """
        out = np.array(block, dtype=np.float64, copy=True)
        if not self.coeffsLoaded:
            return out

        for chIdx in range(self.numChannels):
            setIdx = chIdx if self.enableNChCoeffs else 0
            x = out[:, chIdx]
            for stageIdx in range(self.numStages):
                fb, gaa, gab, k, fa = self.current64[setIdx, stageIdx]
                sa = self.state64[stageIdx, 0, chIdx]
                sb = self.state64[stageIdx, 1, chIdx]
                y = np.empty_like(x)
                for sampleIdx in range(x.shape[0]):
                    inp = x[sampleIdx]
                    y[sampleIdx] = (k * inp) + sa
                    saNext = ((fa * inp) + sb) + (gaa * sa)
                    sb = ((fb * inp) + (gab * sa)) + (gaa * sb)
                    sa = saNext
                self.state64[stageIdx, 0, chIdx] = sa
                self.state64[stageIdx, 1, chIdx] = sb
                x = y
            out[:, chIdx] = x
        return out


class CascadeBiquadHighPrecision:
    """Bit-exact model of the TISP CascadeBiquadHighPrecision node. exec() filters one block; an invalid config or
    invalid default tunables raise ValueError."""

    def __init__(self, *, num_channels, num_samples, numStages, pRawCoeffs, smoothingTimeMs=0.0, sampleRate=48000.0,
                 bypassMode=0):
        pRawCoeffs = np.asarray(pRawCoeffs, dtype=f32)
        if int(bypassMode) not in (0, 1):
            raise ValueError("CascadeBiquadHighPrecision: bypass mode must be either zero or one")
        self.numSamples = int(num_samples)
        self.numChannels = int(num_channels)
        self.bypassMode = int(bypassMode)
        # one [numStages, 5] set for all channels, or one set per channel: [numChannels, numStages, 5]
        self.kernel = DSPLIB_cascadeBiquadHighPrecision(
            int(numStages),
            self.numChannels,
            pRawCoeffs.ndim == 3,
            float(smoothingTimeMs) > 0.0,
            cbcs.calc_smoothing_coeff(float(smoothingTimeMs), float(sampleRate), self.numSamples),
        )
        self.kernel.set_coeffs(pRawCoeffs)

    def set(self, pRawCoeffs=None, bypassMode=None):
        """The node's setParams (None keeps the field); returns False when the node would reject it."""
        newBypass = self.bypassMode if bypassMode is None else int(bypassMode)
        if newBypass not in (0, 1):
            return False
        if pRawCoeffs is not None:
            self.kernel.set_coeffs(pRawCoeffs)
        if (self.bypassMode == 1) and (newBypass == 0):
            self.reset()
        self.bypassMode = newBypass
        return True

    def exec(self, x):
        """Filter one block [num_samples, num_channels]; bypass copies it and leaves state and ramp alone."""
        x = np.asarray(x, dtype=f32).reshape(self.numSamples, self.numChannels)
        return x.copy() if self.bypassMode else self.kernel.exec(x)

    def reset(self):
        """Clear the filter state, as the node's cleanInternalBuffers(); the coefficients and a ramp stay."""
        self.kernel.state[:] = 0
        self.kernel.state64[:] = 0
