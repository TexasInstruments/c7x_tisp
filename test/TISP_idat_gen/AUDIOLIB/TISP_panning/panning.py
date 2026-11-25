# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np

# Nominal azimuth of every AUDIOLIB_CHANNEL_TYPE, matching gChannelPositionMap in audiolib.h.
# None marks the LFE, which takes no part in panning.
CHANNEL_AZIMUTH = {
    "FRONT_LEFT": -30.0,
    "FRONT_LEFT_TREBBLE": -30.0,
    "FRONT_LEFT_MID": -30.0,
    "FRONT_LEFT_WOOFER": -30.0,
    "FRONT_RIGHT": 30.0,
    "FRONT_RIGHT_TREBBLE": 30.0,
    "FRONT_RIGHT_MID": 30.0,
    "FRONT_RIGHT_WOOFER": 30.0,
    "FRONT_CENTER": 0.0,
    "LOW_FREQUENCY_EFFECTS": None,
    "SIDE_LEFT": -90.0,
    "SIDE_RIGHT": 90.0,
    "REAR_LEFT": -135.0,
    "REAR_RIGHT": 135.0,
    "TOP_FRONT_LEFT": -45.0,
    "TOP_FRONT_RIGHT": 45.0,
    "TOP_MIDDLE_LEFT": -90.0,
    "TOP_MIDDLE_RIGHT": 90.0,
    "TOP_REAR_LEFT": -135.0,
    "TOP_REAR_RIGHT": 135.0,
    "OVERHEAD": 0.0,
}

DET_EPSILON = 1e-6


class Panning:
    """Reference model of the AUDIOLIB_panning kernel (2D VBAP with exponential gain smoothing).

    Mirrors the kernel: the LFE is excluded, channels sharing an azimuth form one direction ("node") whose gain
    every one of them receives, the pair bracketing the source is chosen with nodes[i] <= az < nodes[i + 1]
    (wrapping round from the last node to the first), and if either pair gain is not positive the single
    nearest node gets unity gain. The running gains start at zero and persist across ``exec`` calls.

    One ``exec`` call processes one mono frame: ``[1, num_samples]`` planar or ``[num_samples, 1]`` interleaved.
    The output is ``[num_channels, num_samples]`` planar or ``[num_samples, num_channels]`` interleaved.
    """

    def __init__(
        self,
        *,
        channel_names,
        num_samples,
        is_interleaved,
        sampling_rate,
        source_azimuth=None,
        smoothing_time=None,
        **_,
    ):
        self.channel_names = list(channel_names)
        self.num_channels = len(self.channel_names)
        self.num_samples = int(num_samples)
        self.is_interleaved = bool(is_interleaved)
        self.sampling_rate = int(sampling_rate)

        speakers = [
            (CHANNEL_AZIMUTH[name], idx)
            for idx, name in enumerate(self.channel_names)
            if CHANNEL_AZIMUTH[name] is not None
        ]
        speakers.sort(key=lambda s: s[0])  # stable: co-located channels keep the caller's order

        self.nodes = []  # [azimuth, [channel indices]]
        for az, idx in speakers:
            if self.nodes and self.nodes[-1][0] == az:
                self.nodes[-1][1].append(idx)
            else:
                self.nodes.append([az, [idx]])
        if len(self.nodes) < 2:
            raise ValueError("layout needs at least two distinct speaker directions")

        # Inverse of the 2x2 unit-vector matrix of each adjacent node pair (the last wraps to node 0)
        self.inv = []
        for i, node in enumerate(self.nodes):
            nxt = self.nodes[(i + 1) % len(self.nodes)]
            rad1 = np.deg2rad(node[0])
            rad2 = np.deg2rad(nxt[0])
            l1x, l1y, l2x, l2y = np.cos(rad1), np.sin(rad1), np.cos(rad2), np.sin(rad2)
            det = l1x * l2y - l1y * l2x
            if abs(det) < DET_EPSILON:
                self.inv.append([[0.0, 0.0], [0.0, 0.0]])  # antipodal: nearest-node fallback
            else:
                inv_det = 1.0 / det
                self.inv.append([[l2y * inv_det, -l2x * inv_det], [-l1y * inv_det, l1x * inv_det]])

        self.target = np.zeros(self.num_channels, dtype=np.float64)
        self.current = np.zeros(self.num_channels, dtype=np.float64)
        self.alpha = 0.0

        # Like the node constructor, which applies its default tunable params: only when they are given.
        # (With a smoothing time > 0 the running gains still start at zero; with 0 they start at the target.)
        if source_azimuth is not None or smoothing_time is not None:
            self.set(0.0 if source_azimuth is None else source_azimuth, 0.0 if smoothing_time is None else smoothing_time)

    @staticmethod
    def _wrap(azimuth):
        a = np.fmod(azimuth + 180.0, 360.0)
        if a < 0.0:
            a += 360.0
        return a - 180.0

    def set(self, source_azimuth, smoothing_time):
        az = self._wrap(float(source_azimuth))
        last = len(self.nodes) - 1

        left = last
        for i in range(last):
            if self.nodes[i][0] <= az < self.nodes[i + 1][0]:
                left = i
                break
        right = 0 if left == last else left + 1

        az_rad = np.deg2rad(az)
        sx, sy = np.cos(az_rad), np.sin(az_rad)
        m = self.inv[left]
        g1 = m[0][0] * sx + m[0][1] * sy
        g2 = m[1][0] * sx + m[1][1] * sy

        target = np.zeros(self.num_channels, dtype=np.float64)
        if g1 > 0.0 and g2 > 0.0:
            inv_norm = 1.0 / np.sqrt(g1 * g1 + g2 * g2)
            target[self.nodes[left][1]] = g1 * inv_norm
            target[self.nodes[right][1]] = g2 * inv_norm
        else:
            dist = [abs(az - n[0]) for n in self.nodes]
            dist = [360.0 - d if d > 180.0 else d for d in dist]
            target[self.nodes[int(np.argmin(dist))][1]] = 1.0

        self.target = target
        samples_per_tc = self.sampling_rate * (float(smoothing_time) / 1000.0)
        if samples_per_tc <= 0.0:
            self.alpha = 0.0
            self.current = target.copy()
        else:
            self.alpha = float(np.exp(-1.0 / samples_per_tc))

    def exec(self, x):
        x = np.asarray(x, dtype=np.float64).reshape(-1)  # mono frame, num_samples values
        n = np.arange(1, self.num_samples + 1, dtype=np.float64)
        # g[n] = alpha * g[n-1] + (1 - alpha) * target  =>  g[n] = target + (g[0] - target) * alpha^n
        decay = np.power(self.alpha, n)[:, None]  # (num_samples, 1); alpha == 0 gives the target directly
        gains = self.target[None, :] + (self.current - self.target)[None, :] * decay  # (num_samples, num_channels)
        self.current = gains[-1, :].copy()
        y = (x[:, None] * gains).astype(np.float32)  # (num_samples, num_channels)
        return y if self.is_interleaved else y.T.copy()


if __name__ == "__main__":
    # Source on a speaker: all gain on that speaker
    k = Panning(channel_names=["FRONT_LEFT", "FRONT_RIGHT"], num_samples=4, is_interleaved=1, sampling_rate=48000)
    k.set(-30.0, 0.0)
    assert np.allclose(k.target, [1.0, 0.0])
    # Centre of a symmetric pair: equal power split
    k.set(0.0, 0.0)
    assert np.allclose(k.target, [np.sqrt(0.5), np.sqrt(0.5)])
    # Co-located drivers share their direction's full gain, LFE stays at zero
    k = Panning(
        channel_names=["FRONT_LEFT_TREBBLE", "FRONT_LEFT_WOOFER", "LOW_FREQUENCY_EFFECTS", "FRONT_RIGHT"],
        num_samples=4,
        is_interleaved=0,
        sampling_rate=48000,
    )
    k.set(-30.0, 0.0)
    assert np.allclose(k.target, [1.0, 1.0, 0.0, 0.0])
    # Smoothing starts from zero and approaches the target
    k.set(-30.0, 1.0)
    k.current[:] = 0.0
    y = k.exec(np.ones(4))
    assert 0.0 < y[0, 0] < y[0, 3] < 1.0 and np.all(y[2, :] == 0.0)
    print("panning reference OK")
