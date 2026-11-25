# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import os
import sys

import numpy as np

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "TISP_muteNCh"))
from muteNCh import MuteNCh  # noqa: E402


class IsolateNCh:
    """Reference model of the IsolateNCh node: the muteNCh gain model driven by isolate flags.

    While any channel is isolated, every channel that is not isolated is muted (target gain 0); while none is,
    every channel plays (target gain 1). The node starts at rest on the gains of its initial flags (the constructor
    follows the kernel's set with a hard set), so with the default pInitialIsolated = pIsolated the gains are
    constant. Pass a different pInitialIsolated to model a fade from the initial gains to those of pIsolated.
    """

    def __init__(
        self,
        *,
        num_samples,
        num_channels,
        in_dtype,
        is_interleaved,
        samplingRate,
        fadeTime,
        fadeType,
        pIsIsolated,
        bypassMode=0,
        pInitialIsolated=None,
    ):
        numChannels = int(num_channels)
        self._kernel = MuteNCh.from_gains(
            dType=np.dtype(str(in_dtype)).name,
            numChannels=numChannels,
            numSamples=int(num_samples),
            samplingRate=int(samplingRate),
            fadeTime=float(fadeTime),
            fadeType=MuteNCh.FADE_TYPES[int(fadeType)] if not isinstance(fadeType, str) else fadeType.upper(),
            initialGain=self.gains(pIsIsolated if pInitialIsolated is None else pInitialIsolated, numChannels),
            targetGain=self.gains(pIsIsolated, numChannels),
            isInterleaved=bool(is_interleaved),
            bypassMode=bypassMode,
        )

    @staticmethod
    def gains(flags, numChannels):
        """Per-channel gain for isolate flags (scalar applies to every channel): 0 for a non-isolated channel while
        any channel is isolated, else 1."""
        flags = np.asarray(flags).reshape(-1)
        if flags.size == 1:
            flags = np.repeat(flags, numChannels)
        if flags.size != numChannels:
            raise ValueError(f"pIsIsolated has {flags.size} flags, expected 1 or num_channels = {numChannels}")
        if not np.isin(flags, (0, 1)).all():
            raise ValueError(f"isolate flags must be 0 or 1, got {flags.tolist()}")
        anyIsolated = bool((flags == 1).any())
        return [0.0 if (anyIsolated and f == 0) else 1.0 for f in flags]

    def exec(self, pInLocal):
        """Process one frame in the kernel layout; the gains applied are in self.last_gain_frame."""
        out = self._kernel.exec(pInLocal)
        self.last_gain_frame = self._kernel.last_gain_frame
        return out
