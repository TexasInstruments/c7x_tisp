# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class UpSample:
    """Reference model of the upSample kernel (zero insertion, MATLAB upsample(x, n, phase)).

    Input sample k of every channel lands at output sample index phase + k * up_sample_ratio; all
    other output samples are 0. No anti-imaging filtering is applied.

        upsample([1 2 3 4], 3)     -> [1 0 0 2 0 0 3 0 0 4 0 0]
        upsample([1 2 3 4], 3, 1)  -> [0 1 0 0 2 0 0 3 0 0 4 0]

    One ``exec`` call processes one frame: ``[num_samples, num_channels]`` when
    ``is_interleaved`` else ``[num_channels, num_samples]``. The output has the same layout
    with ``up_sample_ratio * num_samples`` samples.
    """

    def __init__(
        self,
        *,
        num_samples,
        num_channels,
        in_dtype,
        is_interleaved,
        up_sample_ratio,
        phase=0,
        **_,
    ):
        self.num_samples = int(num_samples)
        self.num_channels = int(num_channels)
        self.is_interleaved = bool(is_interleaved)
        self.dtype = np.dtype(in_dtype)
        self.up_sample_ratio = int(up_sample_ratio)
        self.phase = int(phase)
        if self.up_sample_ratio < 1:
            raise ValueError("up_sample_ratio must be >= 1 (got %d)" % self.up_sample_ratio)
        if not (0 <= self.phase < self.up_sample_ratio):
            raise ValueError(
                "phase must satisfy 0 <= phase < up_sample_ratio (got phase=%d, up_sample_ratio=%d)"
                % (self.phase, self.up_sample_ratio)
            )

    def out_samples(self):
        """Output samples per channel."""
        return self.up_sample_ratio * self.num_samples

    def exec(self, x):
        """Zero-insert one frame along the sample axis."""
        x = np.asarray(x, dtype=self.dtype)
        if self.is_interleaved:
            # rows = samples, columns = channels
            y = np.zeros((self.out_samples(), x.shape[1]), dtype=self.dtype)
            y[self.phase :: self.up_sample_ratio, :] = x
        else:
            # rows = channels, columns = samples
            y = np.zeros((x.shape[0], self.out_samples()), dtype=self.dtype)
            y[:, self.phase :: self.up_sample_ratio] = x
        return y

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
    x = np.array([[1, 2, 3, 4]], dtype=np.float32)
    k0 = UpSample(num_samples=4, num_channels=1, in_dtype="float32", is_interleaved=0, up_sample_ratio=3)
    k1 = UpSample(num_samples=4, num_channels=1, in_dtype="float32", is_interleaved=0, up_sample_ratio=3, phase=1)
    assert k0.exec(x).ravel().tolist() == [1, 0, 0, 2, 0, 0, 3, 0, 0, 4, 0, 0]
    assert k1.exec(x).ravel().tolist() == [0, 1, 0, 0, 2, 0, 0, 3, 0, 0, 4, 0]

    xi = np.array([[1, 2], [3, 4]], dtype=np.float64)  # 2 samples, 2 channels
    ki = UpSample(num_samples=2, num_channels=2, in_dtype="float64", is_interleaved=1, up_sample_ratio=3, phase=1)
    assert ki.exec(xi).tolist() == [[0, 0], [1, 2], [0, 0], [0, 0], [3, 4], [0, 0]]
    print("upSample reference OK")
