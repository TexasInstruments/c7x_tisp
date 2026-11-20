# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import os
import sys

import numpy as np
from scipy import signal

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from cascadeBiquadHighPrecision import IDENTITY_RAW, NUM_RAW_COEFS  # noqa: E402

SAMPLE_RATE = 48000.0
LOW_HPF_FREQ = 10.0  # cutoff of the low frequency high-pass stress case, in Hz
MID_HPF_FREQ = 40.0  # cutoff of the high-pass that is retuned to the low frequency one, in Hz
IDENTITY_PROB = 0.4  # probability of a stage being an identity stage in a bypassMix set
MIN_STAGE_POWER_GAIN = 0.25  # a bypassMixLevel stage passes at least this share of white noise power
IMPULSE_LEN = 8192  # impulse response length used to measure the power gain of a stage


def raw_from_ba(b, a):
    """Return [b0, b1, b2, a1, a2] normalized so that a0 = 1."""
    b = np.r_[np.asarray(b, dtype=float), np.zeros(3)][:3]
    a = np.r_[np.asarray(a, dtype=float), np.zeros(3)][:3]
    return np.r_[b / a[0], a[1:] / a[0]]


def gen_active_stage(rng):
    """Draw a random stable audio biquad (or first order section)."""
    kind = rng.choice(
        ["lpf", "hpf", "peq", "lowShelf", "highShelf", "notch", "allpass", "lpf1", "hpf1"]
    )
    freq = 10.0 ** rng.uniform(np.log10(20.0), np.log10(20000.0))
    q = rng.uniform(0.5, 4.0)
    gainDb = rng.uniform(-12.0, 12.0)
    w0 = 2.0 * np.pi * freq / SAMPLE_RATE
    cosW0 = np.cos(w0)
    alpha = np.sin(w0) / (2.0 * q)
    gainLin = 10.0 ** (gainDb / 40.0)

    if kind == "lpf":
        b, a = signal.iirfilter(2, freq, btype="lowpass", ftype="butter", fs=SAMPLE_RATE)
    elif kind == "hpf":
        b, a = signal.iirfilter(2, freq, btype="highpass", ftype="butter", fs=SAMPLE_RATE)
    elif kind == "lpf1":
        b, a = signal.iirfilter(1, freq, btype="lowpass", ftype="butter", fs=SAMPLE_RATE)
    elif kind == "hpf1":
        b, a = signal.iirfilter(1, freq, btype="highpass", ftype="butter", fs=SAMPLE_RATE)
    elif kind == "peq":
        b = [1.0 + alpha * gainLin, -2.0 * cosW0, 1.0 - alpha * gainLin]
        a = [1.0 + alpha / gainLin, -2.0 * cosW0, 1.0 - alpha / gainLin]
    elif kind == "notch":
        b = [1.0, -2.0 * cosW0, 1.0]
        a = [1.0 + alpha, -2.0 * cosW0, 1.0 - alpha]
    elif kind == "allpass":
        b = [1.0 - alpha, -2.0 * cosW0, 1.0 + alpha]
        a = [1.0 + alpha, -2.0 * cosW0, 1.0 - alpha]
    else:
        # RBJ shelving filters
        sqA = 2.0 * np.sqrt(gainLin) * alpha
        if kind == "lowShelf":
            b = [
                gainLin * ((gainLin + 1) - (gainLin - 1) * cosW0 + sqA),
                2 * gainLin * ((gainLin - 1) - (gainLin + 1) * cosW0),
                gainLin * ((gainLin + 1) - (gainLin - 1) * cosW0 - sqA),
            ]
            a = [
                (gainLin + 1) + (gainLin - 1) * cosW0 + sqA,
                -2 * ((gainLin - 1) + (gainLin + 1) * cosW0),
                (gainLin + 1) + (gainLin - 1) * cosW0 - sqA,
            ]
        else:
            b = [
                gainLin * ((gainLin + 1) + (gainLin - 1) * cosW0 + sqA),
                -2 * gainLin * ((gainLin - 1) + (gainLin + 1) * cosW0),
                gainLin * ((gainLin + 1) + (gainLin - 1) * cosW0 - sqA),
            ]
            a = [
                (gainLin + 1) - (gainLin - 1) * cosW0 + sqA,
                2 * ((gainLin - 1) - (gainLin + 1) * cosW0),
                (gainLin + 1) - (gainLin - 1) * cosW0 - sqA,
            ]

    return raw_from_ba(b, a)


def stage_power_gain(raw):
    """Return the power gain of a stage for white noise input: the energy of its impulse response."""
    impulse = np.zeros(IMPULSE_LEN)
    impulse[0] = 1.0
    b = raw[:3].astype(float)
    a = np.r_[1.0, raw[3:].astype(float)]
    return float(np.sum(signal.lfilter(b, a, impulse) ** 2))


def gen_level_stage(rng):
    """Draw an active stage that keeps at least MIN_STAGE_POWER_GAIN of the white noise power."""
    while True:
        raw = gen_active_stage(rng)
        if stage_power_gain(raw) >= MIN_STAGE_POWER_GAIN:
            return raw


def gen_coeff_set(kind, numSets, numStages, rng):
    """Generate direct-form coefficients [numSets, numStages, 5] or None."""
    if kind == "none":
        return None

    raw = np.zeros((numSets, numStages, NUM_RAW_COEFS))
    for setIdx in range(numSets):
        if kind == "identity":
            isIdentity = np.ones(numStages, dtype=bool)
        elif kind in ("bypassMix", "bypassMixLevel"):
            isIdentity = rng.random(numStages) < IDENTITY_PROB
            # keep at least one active stage and, with 2+ stages, one identity stage
            activeIdx = rng.integers(numStages)
            isIdentity[activeIdx] = False
            if (numStages > 1) and (not np.any(isIdentity)):
                isIdentity[(activeIdx + 1 + rng.integers(numStages - 1)) % numStages] = True
        else:
            isIdentity = np.zeros(numStages, dtype=bool)

        for stageIdx in range(numStages):
            if isIdentity[stageIdx]:
                raw[setIdx, stageIdx] = IDENTITY_RAW
            elif kind in ("lowHpf", "midHpf"):
                b, a = signal.iirfilter(
                    2,
                    LOW_HPF_FREQ if kind == "lowHpf" else MID_HPF_FREQ,
                    btype="highpass",
                    ftype="butter",
                    fs=SAMPLE_RATE,
                )
                raw[setIdx, stageIdx] = raw_from_ba(b, a)
            elif kind == "bypassMixLevel":
                raw[setIdx, stageIdx] = gen_level_stage(rng)
            else:
                raw[setIdx, stageIdx] = gen_active_stage(rng)

    return raw.astype(np.float32)
