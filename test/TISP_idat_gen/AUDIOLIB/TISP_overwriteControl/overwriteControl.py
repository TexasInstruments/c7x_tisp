# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class OverwriteControl:
    """Per-channel overwrite: a channel with a non-zero flag is replaced by its constant, any other channel is copied.

    Models the node on top of AUDIOLIB_overwriteControl. The constants are always float32. For int32 data a
    constant is rounded half to even to an integer and saturated to the int32 range, NaN and +-Inf give 0.
    The model keeps no state: set() takes effect from the next exec().
    """

    INT32_MIN = -2147483648
    INT32_MAX = 2147483647

    def __init__(self, dType="float", numChannels=1, isInterleaved=0, overwrite=None, value=None):
        """Initialize the OverwriteControl class with private members.

        Args:
            dType (str): Data type, "float" or "int32_t"
            numChannels (int): Number of channels
            isInterleaved (int): Whether data is interleaved (1) or planar (0)
            overwrite (array or None): Per-channel flags to load through set(); None copies every channel
            value (array or None): Per-channel constants to load through set(); None uses 0
        """
        self._isInt = dType.lower().startswith("i")
        self._numChannels = int(numChannels)
        self._isInterleaved = int(isInterleaved)
        self._overwrite = np.zeros(self._numChannels, dtype=np.int32)
        self._word = np.zeros(self._numChannels, dtype=self._outDtype())
        if overwrite is not None:
            self.set(overwrite, value if value is not None else np.zeros(self._numChannels))

    def _outDtype(self):
        return np.int32 if self._isInt else np.float32

    def _convert(self, value):
        """The constants as the data type of the buffers."""
        value = np.asarray(value, dtype=np.float32)
        if not self._isInt:
            return value.copy()
        v = value.astype(np.float64)
        out = np.zeros(v.shape, dtype=np.int64)
        finite = np.isfinite(v)
        # np.rint rounds half to even
        out[finite] = np.clip(np.rint(v[finite]), self.INT32_MIN, self.INT32_MAX).astype(np.int64)
        return out.astype(np.int32)

    def set(self, overwrite, value):
        """Load new per-channel flags and constants, as one setParams() call does.

        Args:
            overwrite (array): Per-channel flag; non-zero overwrites the channel
            value (array): Per-channel float32 constant written to the overwritten channels
        """
        self._overwrite = np.asarray(overwrite, dtype=np.int32).copy()
        self._word = self._convert(value)

    def exec(self, in0):
        """Process audio: one frame, or a stack of frames.

        Args:
            in0 (np.ndarray): [numSamples, numChannels] when interleaved, [numChannels, numSamples] when planar,
                              optionally with a leading frame axis

        Returns:
            np.ndarray: the output, in the layout of the input
        """
        in0 = np.asarray(in0)
        mask = self._overwrite != 0
        out = in0.copy()
        chAxis = -1 if self._isInterleaved else -2
        out = np.moveaxis(out, chAxis, -1)
        out[..., mask] = self._word[mask].astype(out.dtype)
        return np.moveaxis(out, -1, chAxis)
