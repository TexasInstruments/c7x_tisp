# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np

# CSV / C type names -> numpy dtype names
_NP_DTYPE = {"float": "float32", "double": "float64"}
_FADE_TYPES = {0: "SYMMETRIC", 1: "SMOOTH"}
# The node sends at least -120 dB to the kernel: a symmetric ramp cannot reach or start from 0
GAIN_FLOOR = np.float32(1.0e-6)


def gain_to_linear(gain, gain_unit=0):
    """Node gain in its unit (0 linear, 1 dB) -> linear float32, as the node's powf(10, dB / 20)."""
    f32 = np.float32
    if int(gain_unit) == 1:
        return f32(np.power(f32(10.0), f32(gain) / f32(20.0)))
    return f32(gain)


def _fade_type(value):
    """fadeType as the CSV string or the descriptor's enum integer -> 'SYMMETRIC' / 'SMOOTH'."""
    if isinstance(value, str):
        return value.upper()
    return _FADE_TYPES[int(value)]


class GainSmoothing:
    """Reference model of the gainSmoothing kernel: one gain applied to every channel, ramping
    from the running gain to targetGain over fadeTime ms.

    One ``exec`` call processes one frame: ``[num_samples, num_channels]`` when
    ``is_interleaved`` else ``[num_channels, num_samples]``. The running gain is kept across
    frames, so successive ``exec`` calls continue the ramp.
    """

    def __init__(
        self,
        *,
        num_samples,
        num_channels,
        in_dtype="float32",
        is_interleaved,
        samplingRate=48000.0,
        targetGain=1.0,
        fadeTime=0.0,
        fadeType="SYMMETRIC",
        currentGain=1.0,
        bypassMode=0,
        gainUnit=0,
        **_,
    ):
        self.dtype = np.dtype(_NP_DTYPE.get(str(in_dtype), str(in_dtype))).type
        self.num_samples = int(num_samples)
        self.num_channels = int(num_channels)
        self.is_interleaved = bool(is_interleaved)
        self.bypass = bool(bypassMode)
        self.fade_type = _fade_type(fadeType)
        self.fade_time = float(fadeTime)
        self.sampling_rate = float(samplingRate)
        self.target = self.dtype(max(gain_to_linear(targetGain, gainUnit), GAIN_FLOOR))

        dtype = self.dtype
        # currentGain here is the kernel's starting running gain, linear (the kernel init value 1.0). It is not the
        # CSV currentGain: that is the node's default targetGain in gainUnit, replaced before the first frame
        # by targetGain, so it never reaches the output
        self.gain = dtype(float(currentGain))   # running gain: the last gain applied
        self.last = self.gain                    # last sample of the previous frame (SMOOTH)
        self.frame = 0

        if self.bypass:
            return                              # bypass copies the input; no ramp is computed
        if self.fade_type == "SYMMETRIC":
            if self.gain <= dtype(0.0) or self.target <= dtype(0.0):
                raise ValueError("Symmetric fading requires positive gains.")
            # kernel: totalFadeSamples = (fadeTime * samplingRate) / 1000.0f in float32
            total = dtype(dtype(self.fade_time) * dtype(self.sampling_rate)) / dtype(1000.0)
            self.fade_len = int(total) if (total > dtype(0.0) and self.fade_time > 0) else 0
            if self.fade_len:
                ratio = dtype(self.target / self.gain)
                self.step = dtype(np.power(ratio, dtype(dtype(1.0) / total)))
        elif self.fade_type == "SMOOTH" and self.fade_time > 0.0:
            # kernel: expf(-1.0f / (samplingRate * (fadeTime / 1000.0f))) evaluated in float32
            f32 = np.float32
            time_constant = f32(self.fade_time) / f32(1000.0)
            self.alpha = dtype(np.exp(f32(-1.0) / (f32(self.sampling_rate) * time_constant)))

    def _symmetric_gain(self):
        """Gain curve of the next frame (SYMMETRIC): a constant ratio per sample, then the target."""
        dtype, target = self.dtype, self.target
        curve = np.full(self.num_samples, target, dtype=dtype)
        start = self.frame * self.num_samples
        for s in range(self.num_samples):
            if start + s >= self.fade_len:
                break
            self.gain = dtype(self.gain * self.step)
            curve[s] = min(self.gain, target) if self.step > dtype(1.0) else max(self.gain, target)
        return curve

    def _smooth_gain(self):
        """Gain curve of the next frame (SMOOTH): a one-pole smoother toward the target."""
        dtype, target = self.dtype, self.target
        curve = np.empty(self.num_samples, dtype=dtype)
        if self.fade_time <= 0.0:
            curve[:] = target
            return curve

        one_minus_alpha = dtype(1.0) - self.alpha
        if self.frame > 0 and abs(self.last - target) < dtype(1e-6):
            curve[:] = target
            self.gain = target
        else:
            for s in range(self.num_samples):
                self.gain = self.alpha * self.gain + one_minus_alpha * target
                curve[s] = self.gain
        self.last = curve[-1]
        return curve

    def exec(self, x):
        """Apply the next frame of the gain ramp to one frame of input."""
        # bypass copies the input to the output, leaving the gain unapplied
        if self.bypass:
            return np.array(x, copy=True)

        x = np.asarray(x, dtype=self.dtype)
        if self.fade_type == "SYMMETRIC":
            curve = self._symmetric_gain()
        elif self.fade_type == "SMOOTH":
            curve = self._smooth_gain()
        else:
            curve = np.full(self.num_samples, self.target, dtype=self.dtype)
        self.frame += 1

        return x * (curve[:, np.newaxis] if self.is_interleaved else curve[np.newaxis, :])

    @classmethod
    def generate_inputs(cls, *, num_samples, num_channels, num_blocks=1, min_val=-10, max_val=10, **_):
        """SDK test signal (for gen_data.py only): [channels * num_blocks, samples] float32."""
        return np.random.uniform(
            low=min_val, high=max_val, size=(num_channels * num_blocks, num_samples)
        ).astype("float32")
