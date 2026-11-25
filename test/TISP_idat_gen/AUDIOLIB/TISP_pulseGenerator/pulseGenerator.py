# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


def msec_to_samples(timeMsec, samplingRate):
    """
    Convert a time in milliseconds to a sample count, rounded to nearest,
    using the same float32 operation order as the C kernel.

    Args:
        timeMsec (float): Time in milliseconds.
        samplingRate (int): Sampling rate in Hz.

    Returns:
        int: Number of samples.
    """
    f32 = np.float32
    return int(f32(f32(f32(timeMsec) * f32(samplingRate)) / f32(1000.0)) + f32(0.5))


def pulse_samples(period, onTime, samplingRate):
    """
    Convert the period and on-time to samples, as AUDIOLIB_pulseGenerator_set does.

    Args:
        period (float): Total period of the pulse in milliseconds.
        onTime (float): Duration of the 1.0 portion of the pulse in milliseconds.
        samplingRate (int): Sampling rate in Hz.

    Returns:
        (int, int): periodSamples (at least 1) and onTimeSamples.
    """
    periodSamples = max(msec_to_samples(period, samplingRate), 1)
    onTimeSamples = msec_to_samples(onTime, samplingRate)
    return periodSamples, onTimeSamples


class PulseGenerator:
    """Reference model of the pulseGenerator kernel (periodic rectangular pulse).

    Same ms-to-samples rounding and per-sample counter as AUDIOLIB_pulseGenerator, run one frame per exec() with the
    sample counter carried from frame to frame; set() changes the parameters and keeps the counter.

    PulseGenerator(**operator parameters)  as the node is built from the descriptor (TVM pyeval): num_samples,
                                           in_dtype, samplingRate, period, onTime, isOn.

    It takes keyword arguments by name only: a misspelt or unknown name raises TypeError instead of falling back to a
    default.
    """

    def __init__(self, *, num_samples, in_dtype, samplingRate, period, onTime, isOn):
        """Build the model from the operator's parameters, as the node is built from the descriptor.

        After AUDIOLIB_pulseGenerator_init() the sample counter is 0, and set() applies period, onTime and isOn.

        Args:
            num_samples (int): Number of output samples per frame
            in_dtype (str or dtype): Data type, e.g., "float32"
            samplingRate (int): Sampling rate in Hz
            period (float): Total period of the pulse in milliseconds
            onTime (float): Duration of the 1.0 part of each period in milliseconds
            isOn (int): 1 runs the pulse, 0 stops it after the current period
        """
        self._dType = np.dtype(str(in_dtype)).name
        self._numSamples = int(num_samples)
        self._samplingRate = int(samplingRate)
        self.init()
        self.set(period, onTime, isOn)

    def init(self):
        """Create the sample counter carried from frame to frame (called by the constructor)."""
        self._count = 0

    def set(self, period, onTime, isOn):
        """Change the pulse parameters, as AUDIOLIB_pulseGenerator_set does; the sample counter is kept.

        Args:
            period (float): Total period of the pulse in milliseconds
            onTime (float): Duration of the 1.0 part of each period in milliseconds
            isOn (int): 1 runs the pulse, 0 stops it after the current period
        """
        if not (float(period) >= 0.0 and float(onTime) >= 0.0):
            raise ValueError(f"period and onTime must be >= 0 ms, got period={period!r}, onTime={onTime!r}")
        if int(isOn) not in (0, 1):
            raise ValueError(f"isOn must be 0 or 1, got {isOn!r}")
        self._periodSamples, self._onTimeSamples = pulse_samples(period, onTime, self._samplingRate)
        self._isOn = int(isOn)

    def exec(self):
        """Generate one frame and advance the sample counter.

        When isOn is 0, the current period is completed and the output then stays at 0.0 with the counter held at 0.

        Returns:
            numpy.ndarray: num_samples output samples.
        """
        count = self._count
        pOutLocal = np.zeros(self._numSamples, dtype=self._dType)
        for i in range(self._numSamples):
            # idle: isOn is cleared and the last period has finished
            if (self._isOn == 0) and (count == 0):
                pOutLocal[i] = 0.0
            else:
                pOutLocal[i] = 1.0 if count < self._onTimeSamples else 0.0
                count += 1
                if count >= self._periodSamples:
                    count = 0
        self._count = count
        return pOutLocal
