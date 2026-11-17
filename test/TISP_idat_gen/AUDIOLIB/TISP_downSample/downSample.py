# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class DownSample:
    """Reference model of the downSample kernel (decimation, MATLAB downsample(x, n, phase)).

    Output sample k of every channel is input sample phase + k * down_sample_ratio. No
    anti-aliasing filtering is applied.

        downsample([1 2 3 4 5 6 7 8 9], 3)     -> [1 4 7]
        downsample([1 2 3 4 5 6 7 8 9], 3, 1)  -> [2 5 8]

    One ``exec`` call processes one frame: ``[num_samples, num_channels]`` when
    ``is_interleaved`` else ``[num_channels, num_samples]``. The output has the same layout
    with ``ceil((num_samples - phase) / down_sample_ratio)`` samples.
    """

    def __init__(
        self,
        *,
        num_samples,
        num_channels,
        in_dtype,
        is_interleaved,
        down_sample_ratio,
        phase=0,
        **_,
    ):
        self.num_samples = int(num_samples)
        self.num_channels = int(num_channels)
        self.is_interleaved = bool(is_interleaved)
        self.dtype = np.dtype(in_dtype)
        self.down_sample_ratio = int(down_sample_ratio)
        self.phase = int(phase)
        if self.down_sample_ratio < 1:
            raise ValueError("down_sample_ratio must be >= 1 (got %d)" % self.down_sample_ratio)
        if not (0 <= self.phase < self.down_sample_ratio):
            raise ValueError(
                "phase must satisfy 0 <= phase < down_sample_ratio (got phase=%d, down_sample_ratio=%d)"
                % (self.phase, self.down_sample_ratio)
            )

    def out_samples(self):
        """Output samples per channel = ceil((num_samples - phase) / down_sample_ratio)."""
        return (self.num_samples - self.phase + self.down_sample_ratio - 1) // self.down_sample_ratio

    def exec(self, x):
        """Decimate one frame along the sample axis."""
        x = np.asarray(x, dtype=self.dtype)
        if self.is_interleaved:
            # rows = samples, columns = channels
            return x[self.phase :: self.down_sample_ratio, :].copy()
        # rows = channels, columns = samples
        return x[:, self.phase :: self.down_sample_ratio].copy()

    @classmethod
    def generate_inputs(
        cls,
        *,
        num_samples,
        num_channels,
        in_dtype,
        is_interleaved,
        num_blocks=1,
        min_val=-10.0,
        max_val=10.0,
        **_,
    ):
        """SDK test signal (for gen_data.py only).

        Returns:
            list of ``num_blocks`` frames, each (channels, samples), or (samples, channels)
            when interleaved.
        """
        dtype = np.dtype(in_dtype)
        frames = []
        for _blk in range(num_blocks):
            x = np.random.uniform(low=min_val, high=max_val, size=(num_channels, num_samples)).astype(dtype)
            frames.append(x.T.copy() if is_interleaved else x)
        return frames


if __name__ == "__main__":
    x = np.array([[1, 2, 3, 4, 5, 6, 7, 8, 9]], dtype=np.float32)
    for ph, ref in ((0, [1, 4, 7]), (1, [2, 5, 8]), (2, [3, 6, 9])):
        k = DownSample(num_samples=9, num_channels=1, in_dtype="float32", is_interleaved=0, down_sample_ratio=3, phase=ph)
        assert k.out_samples() == 3
        assert k.exec(x).ravel().tolist() == ref

    xd = np.array([[1.5, -2.25, 3.0, 4.0, 5.0]], dtype=np.float64)
    kd = DownSample(num_samples=5, num_channels=1, in_dtype="float64", is_interleaved=0, down_sample_ratio=2, phase=1)
    yd = kd.exec(xd)
    assert yd.dtype == np.float64 and yd.ravel().tolist() == [-2.25, 4.0]

    xi = np.array([[1, 2], [3, 4], [5, 6], [7, 8]], dtype=np.float64)  # 4 samples, 2 channels
    ki0 = DownSample(num_samples=4, num_channels=2, in_dtype="float64", is_interleaved=1, down_sample_ratio=2)
    ki1 = DownSample(num_samples=4, num_channels=2, in_dtype="float64", is_interleaved=1, down_sample_ratio=2, phase=1)
    assert ki0.exec(xi).tolist() == [[1, 2], [5, 6]]
    assert ki1.exec(xi).tolist() == [[3, 4], [7, 8]]
    print("downSample reference OK")
