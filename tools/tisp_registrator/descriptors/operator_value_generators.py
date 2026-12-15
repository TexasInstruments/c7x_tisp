"""Operator-specific value generators: the math one operator's parameters need (a stable biquad
cascade, a lowpass tap set), kept apart from the general-purpose ones in value_generators.py.

Adding a function
-----------------
1. Write it here. Decorator arguments must be plain literals (the tool reads them as text).

       @value_generator("ramp_gains", needs=("max_db",), operator_specific=True)
       def ramp_gains(req: Request):
           # req.shape: e.g. [num_channels]; req.rule: the rule's keys; req.rng: the only random source
           top = float(req.rule["max_db"])
           return [10 ** (top * i / max(1, req.shape[0] - 1) / 20) for i in range(req.shape[0])]

2. In the custom operator tool: Signal chain tests > Test ranges > pick the
   parameter > generator "operator_specific" > function "ramp_gains" > fill max_db.

3. The tool writes it to the descriptor (tisp/operators/<op>.json):

       "test": {"signal_chain": {"ranges": {
           "pGains": {"generator": "operator_specific", "function": "ramp_gains", "max_db": -6}
       }}}

   The generator checks it at start-up (unknown function, missing or extra key) and stops
   naming the operator and parameter.

value_generators.py imports this module last, so OPERATOR_FUNCTIONS holds every function here.
"""

import functools
import math

import numpy as np

from .value_generators import Request, value_generator


@value_generator("peaking_eq", needs=("max_cut_db", "q", "freq"), operator_specific=True)
def peaking_eq(req: Request):
    """Peaking-EQ cut sections [b0, b1, b2, a1, a2] (RBJ audio EQ cookbook), one row per section:
    each cuts a random band and is unity elsewhere, so a cascade stays near 0 dB across the band
    and never above it (no overflow, and no collapse to silence as cascades of sections that are
    below unity everywhere do). The cascade's cut budget `max_cut_db` is split over its sections
    (each cuts at most max_cut_db / sections, so the whole cascade never cuts more than
    max_cut_db at any frequency); `q` = [lo, hi] bandwidth; `freq` = [lo, hi] centre frequency
    as a fraction of Nyquist, log-uniform. A low centre frequency or a high Q puts the poles near
    the unit circle, which multiplies the float32 rounding difference between kernel and
    reference (10x on a 100-section cascade), so the rule keeps both moderate."""
    if len(req.shape) != 2 or req.shape[1] != 5:
        raise ValueError(f"peaking_eq needs a [sections, 5] shape, got {req.shape}")
    sections = req.shape[0]
    depth = float(req.rule["max_cut_db"]) / max(1, sections)
    q_lo, q_hi = (float(x) for x in req.rule["q"])
    f_lo, f_hi = (float(x) for x in req.rule["freq"])
    coeffs = []
    for _ in range(sections):
        w0 = math.pi * math.exp(req.rng.uniform(math.log(f_lo), math.log(f_hi)))
        gain = 10.0 ** (-req.rng.uniform(0.0, depth) / 40.0)       # A < 1: a cut
        alpha = math.sin(w0) / (2.0 * req.rng.uniform(q_lo, q_hi))
        a0 = 1.0 + alpha / gain
        row = [(1.0 + alpha * gain) / a0, -2.0 * math.cos(w0) / a0, (1.0 - alpha * gain) / a0,
               -2.0 * math.cos(w0) / a0, (1.0 - alpha / gain) / a0]
        coeffs.append([round(x, 6) for x in row])
    return coeffs


_LOWPASS_HALF_WIDTH = 8


@value_generator("windowed_lowpass", needs=("cutoff",), operator_specific=True)
def windowed_lowpass(req: Request):
    """Rows of lowpass taps: a short centered Hamming-windowed sinc padded with trailing zeros
    (delay <= _LOWPASS_HALF_WIDTH samples, so long filters answer at once and passband ripple stays
    within ~0.2%, keeping DC gain near unity even across deep cascades without exceeding 0 dB)."""
    rows, taps = req.shape if len(req.shape) == 2 else (1, req.shape[0])
    lo, hi = (float(x) for x in req.rule["cutoff"])
    if req.fast:                  # partition chains: same design, vectorised (np.sin may differ by an ulp per CPU)
        return _windowed_lowpass_fast(req, rows, taps, lo, hi)
    delay = min(_LOWPASS_HALF_WIDTH, (taps - 1) // 2)
    active = 2 * delay + 1
    window = _hamming_centered(delay)
    tail = [0.0] * (taps - active)
    # math.sin, not np.sin: NumPy's SIMD sine may differ by an ulp between CPUs, and the taps must
    # be the same on every machine
    unscaled = []
    for _ in range(rows):
        a = math.pi * req.rng.uniform(lo, hi)
        h = [
            window[n] if n == delay else math.sin(a * (n - delay)) / (a * (n - delay)) * window[n]
            for n in range(active)
        ] + tail
        dc = sum(h) or 1.0
        unscaled.append([x / dc for x in h])
    # dense grid: ripple peaks; one batched transform for every row
    peaks = np.abs(np.fft.rfft(np.array(unscaled), max(4096, 8 * taps), axis=-1)).max(axis=-1)
    out = [[round(x / max(1.0, float(peak) * 1.002), 6) for x in h]   # margin: grid misses ripple tops
           for h, peak in zip(unscaled, peaks)]
    return out if len(req.shape) == 2 else out[0]


def _windowed_lowpass_fast(req: Request, rows: int, taps: int, lo: float, hi: float):
    """windowed_lowpass for Profile.fast_values chains: the same short-delay Hamming-windowed sinc
    design, evaluated with NumPy instead of per-tap math.sin."""
    delay = min(_LOWPASS_HALF_WIDTH, (taps - 1) // 2)
    active = 2 * delay + 1
    m = np.arange(active, dtype=np.float64) - delay
    window = 0.54 + 0.46 * np.cos(np.pi * m / (delay + 1)) if delay > 0 else np.ones(1, dtype=np.float64)
    a = np.array([math.pi * req.rng.uniform(lo, hi) for _ in range(rows)])[:, None]
    am = a * m[None, :]
    am[:, delay] = 1.0
    h_active = np.sin(am) / am * window[None, :]
    h_active[:, delay] = window[delay]
    dc = h_active.sum(axis=1, keepdims=True)
    dc[dc == 0] = 1.0
    h_active /= dc
    # ripple-peak grid: 4x the taps on a power of two (the exact path's 8x grid costs seconds at 1e6 taps)
    grid = 1 << (max(4096, 4 * taps) - 1).bit_length()
    peaks = np.abs(np.fft.rfft(h_active, grid, axis=-1)).max(axis=-1)
    out_active = np.round(h_active / np.maximum(1.0, peaks * 1.002)[:, None], 6)
    if taps > active:
        out_active = np.pad(out_active, ((0, 0), (0, taps - active)))
    out = out_active.tolist()
    return out if len(req.shape) == 2 else out[0]


@functools.lru_cache(maxsize=32)
def _hamming_centered(delay: int) -> tuple:
    """Symmetric Hamming window over 2 * delay + 1 taps (windowed_lowpass)."""
    if delay == 0:
        return (1.0,)
    return tuple(0.54 + 0.46 * math.cos(math.pi * (n - delay) / (delay + 1)) for n in range(2 * delay + 1))
