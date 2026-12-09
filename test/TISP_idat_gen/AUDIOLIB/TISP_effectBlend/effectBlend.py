# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: Apache-2.0

import numpy as np

MIX_TYPE_CONSTANT_AMPLITUDE = 0
MIX_TYPE_CONSTANT_ENERGY = 1
GAIN_EPSILON = 1e-6


class EffectBlend:
    """Reference model of the EffectBlend node: out = gDry[n] * dry + gWet[n] * wet.

    Both gains are shared by all channels and follow a per-sample one-pole smoother toward the
    targets set by mix and mixType. Arithmetic order and precision mirror AUDIOLIB_effectBlend_cn.cpp:
    targets and alpha are computed in double, the per-sample math in the data type.
    """

    def __init__(self, dType="float", inSamples=1, inChannels=1, isInterleaved=False, samplingRate=48000.0, *,
                 in_dtype=None, num_samples=None, num_channels=None, is_interleaved=None,
                 mix=None, mixType=MIX_TYPE_CONSTANT_AMPLITUDE, smoothingTime=0.0, **_):
        # The snake_case names are the TVM pyeval harness's; mix, when given, ramps from all-dry like the node.
        if in_dtype is not None:
            dType = in_dtype
        if num_samples is not None:
            inSamples = num_samples
        if num_channels is not None:
            inChannels = num_channels
        if is_interleaved is not None:
            isInterleaved = is_interleaved
        self._npDtype = np.float64 if str(dType).lower() in ("double", "float64") else np.float32
        self._inSamples = int(inSamples)
        self._inChannels = int(inChannels)
        self._isInterleaved = bool(isInterleaved)
        self._samplingRate = float(np.float32(samplingRate))

        # All dry until set() is called.
        self._gainDry = 1.0
        self._gainWet = 0.0
        self._targetDry = 1.0
        self._targetWet = 0.0
        self._alpha = 0.0
        if mix is not None:
            self.set(mix, mixType, smoothingTime)

    @staticmethod
    def target_gains(mix, mixType):
        """Dry and wet target gains (double) for a mix value held as float32 in SetArgs."""
        m = float(np.float32(mix))
        if int(mixType) == MIX_TYPE_CONSTANT_ENERGY:
            return np.sqrt(1.0 - m), np.sqrt(m)
        return 1.0 - m, m

    def set(self, mix, mixType, smoothingTime):
        if not 0.0 <= mix <= 1.0:
            raise ValueError(f"mix {mix} outside [0, 1]")
        if int(mixType) not in (MIX_TYPE_CONSTANT_AMPLITUDE, MIX_TYPE_CONSTANT_ENERGY):
            raise ValueError(f"invalid mixType {mixType}")
        if not 0.0 <= smoothingTime <= 1000.0:
            raise ValueError(f"smoothingTime {smoothingTime} outside [0, 1000]")

        self._targetDry, self._targetWet = self.target_gains(mix, mixType)
        smoothingTime = float(np.float32(smoothingTime))
        if smoothingTime > 0.0:
            self._alpha = float(np.exp(-1.0 / (self._samplingRate * (smoothingTime / 1000.0))))
        else:
            self._alpha = 0.0
            self._gainDry = self._targetDry
            self._gainWet = self._targetWet

    def gains(self):
        """Per-sample (dry, wet) gains of the next frame; advances the running gains."""
        dt = self._npDtype
        alpha = dt(self._alpha)
        oneMinusAlpha = dt(1) - alpha
        targetDry = dt(self._targetDry)
        targetWet = dt(self._targetWet)
        gainDry = dt(self._gainDry)
        gainWet = dt(self._gainWet)
        eps = dt(GAIN_EPSILON)

        converged = (abs(dt(gainDry - targetDry)) < eps) and (abs(dt(gainWet - targetWet)) < eps)
        gDry = np.empty(self._inSamples, dtype=dt)
        gWet = np.empty(self._inSamples, dtype=dt)

        if converged:
            gainDry = targetDry
            gainWet = targetWet
            gDry[:] = gainDry
            gWet[:] = gainWet
        else:
            for n in range(self._inSamples):
                gainDry = dt(dt(alpha * gainDry) + dt(oneMinusAlpha * targetDry))
                gainWet = dt(dt(alpha * gainWet) + dt(oneMinusAlpha * targetWet))
                gDry[n] = gainDry
                gWet[n] = gainWet

        self._gainDry = float(gainDry)
        self._gainWet = float(gainWet)
        return gDry, gWet

    def exec(self, dry, wet):
        """Mixes one frame. dry and wet are flat frames in the buffer layout (planar or interleaved)."""
        dt = self._npDtype
        gDry, gWet = self.gains()

        if self._isInterleaved:
            shape = (self._inSamples, self._inChannels)
            gDry2d = gDry[:, np.newaxis]
            gWet2d = gWet[:, np.newaxis]
        else:
            shape = (self._inChannels, self._inSamples)
            gDry2d = gDry[np.newaxis, :]
            gWet2d = gWet[np.newaxis, :]

        dry2d = np.asarray(dry, dtype=dt).reshape(shape)
        wet2d = np.asarray(wet, dtype=dt).reshape(shape)
        out = (dry2d * gDry2d).astype(dt) + (wet2d * gWet2d).astype(dt)
        return out.astype(dt).reshape(-1)
