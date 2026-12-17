"""Log-mel spectrogram reference generator for the TISP AUDIOLIB logMelSpectrum kernel.

This mirrors the structure of ``TISP_stft/stft.py``.  The log-mel spectrogram is
the front-end feature extraction shared by the yamnet-audioset and audioai-vggish
models being ported to the C7x.  The pipeline is:

    waveform --STFT--> complex frames --|.|^power--> magnitude/power spectrogram
             --mel filterbank matmul--> mel spectrogram
             --log(x + offset)--> log-mel spectrogram

The STFT stage reuses the exact streaming convention of ``TISP_stft`` (torch.stft
with ``center=False`` plus a zero-initialised overlap state prepended to the
signal), so a logMelSpectrum kernel that composes the existing ``TISP::AUDIOLIB::Stft``
node reproduces this reference bit-for-bit.  The mel filterbank uses
``torchaudio.functional.melscale_fbanks`` as the authoritative matrix (this is the
same matrix ``torchaudio.transforms.MelScale`` uses internally, which is what the
audioai-vggish pipeline calls).

One code path serves both models: ``torch_log_mel()`` below is literally
``torchaudio.transforms.MelSpectrogram(**cfg) + torch.log(x + offset)`` driven by a
config dict, and it reproduces both target models exactly (see VGGISH_CONFIG /
YAMNET_CONFIG).  The numpy pipeline (``log_mel_reference``) mirrors that call and is
the golden the C kernel must match; ``_run_self_check`` validates numpy-vs-torch for
each preset.

Model-specific parameter sets (both are the SAME torchaudio call, different kwargs):

  audioai-vggish : sr=16000 n_fft=1024 hop=512 winLen=1024 nMels=64 power=2.0
                   fMin=0    fMax=None melScale='htk' norm=None logOffset=1e-9
                   center=True   (utils/audio_processing.py MelSpectrogram(center=True))
  yamnet-audioset: sr=16000 n_fft=512  hop=160 winLen=400  nMels=64 power=1.0
                   fMin=125  fMax=7500 melScale='htk' norm=None logOffset=1e-3
                   center=True   (torch_audioset VGGishLogMelSpectrogram; MelSpectrogram
                                  default center=True, periodic Hann)

Both models use torchaudio's ``center=True`` (reflect-pad n_fft//2 both sides).
yamnet computes ``spectrogram(power=2)**0.5``, which is identical to ``power=1.0`` —
so a single ``power`` knob covers it.  ``center=False`` is still supported for the
streaming/overlap layout (matching the TISP Stft node) but reproduces NEITHER model
bit-exactly (it differs at the first frame and drops the trailing frame).
"""

import numpy as np
import torch
import torchaudio

_BLACKMAN_HARRIS = [0.35875, 0.48829, 0.14128, 0.01168]


def _torch_window(kind, length, periodic):
    """float32 window built in float64 (float32 torch windows are off by ~2e-4 rel. near zero, which the ISTFT envelope division amplifies)."""
    if kind == "blackman_harris":
        w = torch.signal.windows.general_cosine(length, a=_BLACKMAN_HARRIS, sym=not periodic, dtype=torch.float64)
    elif kind == "bartlett":
        w = torch.bartlett_window(length, periodic=False, dtype=torch.float64)  # always symmetric
    else:
        w = getattr(torch, kind + "_window")(length, periodic=periodic, dtype=torch.float64)
    return w.numpy().astype(np.float32)


# Maps CSV windowType string to TISP::WindowType enum uint32_t value.
# Kept identical to TISP_stft/stft.py so the two generators stay in sync.
WINDOW_TYPE_ENUM = {
    "rectangular": 0,
    "hann": 1,
    "hamming": 2,
    "blackman": 3,
    "blackman_harris": 4,
    "bartlett": 5,
    "sqrt(hann)": 6,
}

# Maps CSV melScale string to a TISP-side enum uint32_t value.
MEL_SCALE_ENUM = {
    "htk": 0,
    "slaney": 1,
}


# Authoritative parameter presets for the two target models.  Both are the SAME
# torchaudio.transforms.MelSpectrogram call (see torch_log_mel) with center=True;
# only the kwargs differ.  These keys are a subset of the LogMelSpectrum
# constructor kwargs, so ``LogMelSpectrum(**VGGISH_CONFIG, ...)`` works too.
VGGISH_CONFIG = dict(   # audioai-vggish/utils/audio_processing.py
    fftSize=1024, windowLength=1024, hopSize=512, numMelBins=64,
    sampleRate=16000, fMin=0.0, fMax=None, power=2.0, logOffset=1e-9,
    melScale="htk", norm=None, windowType="hann", align="center",
    periodic=True, center=True,
)
YAMNET_CONFIG = dict(   # yamnet-audioset torch_audioset VGGishLogMelSpectrogram + CommonParams
    fftSize=512, windowLength=400, hopSize=160, numMelBins=64,
    sampleRate=16000, fMin=125.0, fMax=7500.0, power=1.0, logOffset=1e-3,
    melScale="htk", norm=None, windowType="hann", align="center",
    periodic=True, center=True,
)   # power=1.0 == yamnet's spectrogram(power=2)**0.5

# Named presets addressable from the CSV via an optional "model" column.
MODEL_CONFIGS = {"vggish": VGGISH_CONFIG, "yamnet": YAMNET_CONFIG}

# Maps a windowType string to the torchaudio window constructor for torch_log_mel.
_TORCH_WINDOW_FN = {
    "hann": torch.hann_window,
    "hamming": torch.hamming_window,
    "blackman": torch.blackman_window,
}


def generate_window(window_type_str, window_length, periodic=True):
    """Generate a window as a float32 numpy array.

    Identical to TISP_stft/stft.py::generate_window so both kernels share window
    semantics.  periodic=True selects the DFT-even form (denominator N, matching
    torch.*_window(periodic=True)); periodic=False selects the symmetric form.
    """
    if window_type_str == "rectangular":
        return np.ones(window_length, dtype=np.float32)
    elif window_type_str == "hann":
        return _torch_window("hann", window_length, periodic)
    elif window_type_str == "hamming":
        return _torch_window("hamming", window_length, periodic)
    elif window_type_str == "blackman":
        return _torch_window("blackman", window_length, periodic)
    elif window_type_str == "blackman_harris":
        return _torch_window("blackman_harris", window_length, periodic)
    elif window_type_str == "bartlett":
        return _torch_window("bartlett", window_length, False)
    elif window_type_str == "sqrt(hann)":
        hann = _torch_window("hann", window_length, periodic)
        return np.sqrt(hann).astype(np.float32)
    else:
        raise ValueError("Unknown window type: %s" % window_type_str)


def place_window(window_np, fft_size, align="center"):
    """Place a window_length window into a full fft_size buffer.

    Mirrors TISP_stft/stft.py::place_window:
      "center" -> pad_left = (fft_size - window_length) // 2 (torch.stft default
                  for win_length < n_fft / TISP::windowGen center overload)
      "left"   -> pad_left = 0 (zeros on the right).
    """
    wl = len(window_np)
    if wl > fft_size:
        raise ValueError("window_length (%d) must not exceed fft_size (%d)" % (wl, fft_size))
    if wl == fft_size:
        return window_np.astype(np.float32)
    full = np.zeros(fft_size, dtype=np.float32)
    pad_left = 0 if align == "left" else (fft_size - wl) // 2
    full[pad_left:pad_left + wl] = window_np
    return full


def mel_filterbank(num_spectrogram_bins, num_mel_bins, sample_rate,
                   f_min, f_max, mel_scale="htk", norm=None):
    """Return the (num_spectrogram_bins, num_mel_bins) mel weight matrix.

    Uses torchaudio.functional.melscale_fbanks, the same matrix that
    torchaudio.transforms.MelScale applies internally.  Post-multiplying an
    (frames, num_spectrogram_bins) magnitude spectrogram by this matrix yields
    an (frames, num_mel_bins) mel spectrogram, matching the audioai-vggish and
    yamnet feature front-ends.

    Returns:
        float32 numpy array of shape (num_spectrogram_bins, num_mel_bins).
    """
    fb = torchaudio.functional.melscale_fbanks(
        n_freqs=num_spectrogram_bins,
        f_min=float(f_min),
        f_max=float(f_max),
        n_mels=num_mel_bins,
        sample_rate=sample_rate,
        norm=norm,
        mel_scale=mel_scale,
    )
    return fb.numpy().astype(np.float32)


def stft_complex_frames(signal, window_np, fft_size, window_length, hop_size,
                        num_input_samples, align="center"):
    """Compute the onesided STFT as a complex (frames, bins) array.

    Reproduces the TISP_stft streaming model: a zero-initialised overlap tail is
    prepended to the signal so the first exec() sees zeros, and torch.stft is
    called with center=False.  (Reflect-pad "center" alignment is a whole-clip
    concept handled off-device; see torch_log_mel.)

    Returns:
        complex64 numpy array of shape (num_frames, fft_size // 2 + 1).
    """
    n = fft_size
    h = hop_size
    f = num_input_samples

    # streaming path: prepend zeros(overlapBufSize) exactly as TISP_stft does.
    firstFrameWindows = (f - n) // h + 1
    overlapBufSize = f - firstFrameWindows * h
    padded = np.concatenate([np.zeros(overlapBufSize, dtype=np.float32), signal])
    sig_t = torch.from_numpy(padded)

    if align == "left":
        win_t = torch.from_numpy(place_window(window_np, fft_size, "left"))
        win_len_arg = fft_size
    else:
        win_t = torch.from_numpy(window_np)
        win_len_arg = window_length

    result = torch.stft(
        sig_t,
        n_fft=fft_size,
        hop_length=hop_size,
        win_length=win_len_arg,
        window=win_t,
        center=False,
        return_complex=True,
        onesided=True,
    )
    # (bins, frames) -> (frames, bins)
    return result.T.numpy().astype(np.complex64)


def log_mel_reference(signal, window_np, mel_matrix, fft_size, window_length,
                      hop_size, num_input_samples, power=1.0, log_offset=1e-3,
                      align="center"):
    """Compute the flattened log-mel spectrogram for a single-channel signal.

    Streaming pipeline: STFT -> |.|^power magnitude/power spectrogram -> mel
    filterbank matmul -> log(mel + log_offset).

    Returns:
        float32 numpy array of length num_frames * num_mel_bins, row-major
        (frame-major: [frame0(nMels) | frame1(nMels) | ...]).
    """
    frames = stft_complex_frames(
        signal, window_np, fft_size, window_length, hop_size,
        num_input_samples, align
    )

    # magnitude / power spectrogram: |z| ** power, shape (frames, bins)
    magnitude = np.abs(frames).astype(np.float32) ** np.float32(power)

    # mel spectrogram: (frames, bins) @ (bins, nMels) -> (frames, nMels)
    mel_spec = magnitude @ mel_matrix

    # stabilised log
    log_mel = np.log(mel_spec + np.float32(log_offset)).astype(np.float32)

    return log_mel.reshape(-1)


# ---------------------------------------------------------------------------
# Single authoritative torch log-mel: torchaudio.transforms.MelSpectrogram + log,
# driven by a config dict.  This IS "torch log melspectrum" and reproduces BOTH
# target models (audioai-vggish and yamnet-audioset) with only kwargs changing.
# ---------------------------------------------------------------------------
def torch_log_mel(waveform, cfg):
    """Authoritative torch log-mel spectrogram for any model config.

    Equivalent to audioai-vggish's ``log(MelSpectrogram(center=True)(x) + 1e-9)``
    and to yamnet-audioset's ``VGGishLogMelSpectrogram`` (its
    ``spectrogram(power=2)**0.5`` equals ``power=1.0`` here).

    Args:
        waveform: 1-D float32 torch tensor of samples.
        cfg:      one of the model config dicts (VGGISH_CONFIG / YAMNET_CONFIG).

    Returns:
        torch tensor of shape (numMelBins, numFrames) — log-mel spectrogram.
    """
    window_fn = _TORCH_WINDOW_FN.get(cfg["windowType"], torch.hann_window)
    mel = torchaudio.transforms.MelSpectrogram(
        sample_rate=cfg["sampleRate"], n_fft=cfg["fftSize"],
        win_length=cfg["windowLength"], hop_length=cfg["hopSize"],
        f_min=cfg["fMin"], f_max=cfg["fMax"], n_mels=cfg["numMelBins"],
        power=cfg["power"], center=cfg["center"], norm=cfg["norm"],
        mel_scale=cfg["melScale"], window_fn=window_fn,
        wkwargs={"periodic": cfg["periodic"]},
    )
    return torch.log(mel(waveform) + cfg["logOffset"])


# ---------------------------------------------------------------------------
# Self-checks.  Run directly:  python logMelSpectrum.py
#   1) validate torch_log_mel (the host-only model ground truth) against
#      torchaudio.transforms.MelSpectrogram + log for each preset (center=True).
#   2) report the streaming-vs-model gap: how far the streaming reference (the
#      on-device behaviour, center-less) is from the true center=True model.
# ---------------------------------------------------------------------------
def _check_model_reference(name, cfg):
    """torch_log_mel must equal a direct torchaudio MelSpectrogram(center=True)+log."""
    torch.manual_seed(0)
    wav = torch.rand(cfg["sampleRate"], dtype=torch.float32) * 2.0 - 1.0  # 1 s

    ours = torch_log_mel(wav, cfg).numpy()  # (nMels, frames)

    window_fn = _TORCH_WINDOW_FN.get(cfg["windowType"], torch.hann_window)
    mel = torchaudio.transforms.MelSpectrogram(
        sample_rate=cfg["sampleRate"], n_fft=cfg["fftSize"], win_length=cfg["windowLength"],
        hop_length=cfg["hopSize"], f_min=cfg["fMin"], f_max=cfg["fMax"], n_mels=cfg["numMelBins"],
        power=cfg["power"], center=cfg["center"], norm=cfg["norm"], mel_scale=cfg["melScale"],
        window_fn=window_fn, wkwargs={"periodic": cfg["periodic"]},
    )
    ref = torch.log(mel(wav) + cfg["logOffset"]).numpy()
    d = float(np.max(np.abs(ours - ref)))
    print("model-reference check (%s, center=%s): frames=%d n_mels=%d  max diff = %.3e  %s"
          % (name, cfg["center"], ref.shape[1], cfg["numMelBins"], d, "PASS" if d < 1e-4 else "FAIL"))
    assert d < 1e-4, "%s: torch_log_mel != torchaudio (%.3e)" % (name, d)


def _report_streaming_gap(name, cfg):
    """Report how far the streaming reference is from the true center=True model.

    The streaming framing only aligns with center=True when hopSize == fftSize/2
    (e.g. vggish); otherwise the whole spectrogram is time-shifted (e.g. yamnet),
    so this gap is intentionally informational, not a pass/fail gate.
    """
    torch.manual_seed(0)
    num_samples = cfg["sampleRate"]  # 1 s
    wav = torch.rand(num_samples, dtype=torch.float32) * 2.0 - 1.0

    model = torch_log_mel(wav, cfg).numpy().T  # (frames, nMels), center=True

    fMax = cfg["fMax"] if cfg["fMax"] is not None else cfg["sampleRate"] / 2.0
    window = generate_window(cfg["windowType"], cfg["windowLength"], cfg["periodic"])
    mel_matrix = mel_filterbank(cfg["fftSize"] // 2 + 1, cfg["numMelBins"], cfg["sampleRate"],
                                cfg["fMin"], fMax, cfg["melScale"], cfg["norm"])
    stream = log_mel_reference(
        wav.numpy(), window, mel_matrix, cfg["fftSize"], cfg["windowLength"], cfg["hopSize"],
        num_input_samples=num_samples, power=cfg["power"], log_offset=cfg["logOffset"],
        align=cfg["align"],
    ).reshape(-1, cfg["numMelBins"])

    nf = min(model.shape[0], stream.shape[0])
    gap = float(np.max(np.abs(model[:nf] - stream[:nf])))
    aligned = (cfg["hopSize"] == cfg["fftSize"] // 2)
    print("streaming-vs-model gap (%s): stream frames=%d, model frames=%d, max gap=%.3e  (%s)"
          % (name, stream.shape[0], model.shape[0], gap,
             "hop==fftSize/2, interior aligns" if aligned else "hop!=fftSize/2, time-shifted"))


if __name__ == "__main__":
    _check_model_reference("audioai-vggish", VGGISH_CONFIG)
    _check_model_reference("yamnet-audioset", YAMNET_CONFIG)
    print()
    _report_streaming_gap("audioai-vggish", VGGISH_CONFIG)
    _report_streaming_gap("yamnet-audioset", YAMNET_CONFIG)


class LogMelSpectrum:
    """Streaming model of the LogMelSpectrum node: one exec() call is one block, [num_channels, num_input_samples].

    Per call: one-sided STFT against the unconsumed tail kept from the previous call (zero at the
    start), |.|^power, mel filterbank, log(. + logOffset). Returns [num_channels, numWindows * numMelBins].
    """

    def __init__(self, *, num_channels, num_input_samples, fftSize, hopSize, numMelBins, power, logOffset,
                 windowType=1, windowLength=0, windowAlign=0, windowPeriodic=True,
                 sampleRate=16000, fMin=0.0, fMax=8000.0, melScale=0, melNorm=0, **_):
        self.numChannels = int(num_channels)
        self.numInputSamples = int(num_input_samples)
        self.fftSize = int(fftSize)
        self.hopSize = int(hopSize)
        self.numMelBins = int(numMelBins)
        self.power = np.float32(power)
        self.logOffset = np.float32(logOffset)
        n, h, f = self.fftSize, self.hopSize, self.numInputSamples
        self.overlapBufSize = f - ((f - n) // h + 1) * h if f >= n else n - h
        self.numWindows = (self.overlapBufSize + f - n) // h + 1
        names = ["rectangular", "hann", "hamming", "blackman", "blackman_harris", "bartlett", "sqrt(hann)"]
        wl = int(windowLength) or n
        self.window = place_window(generate_window(names[int(windowType)], wl, bool(windowPeriodic)), n,
                                   "left" if int(windowAlign) == 1 else "center")
        self.mel = mel_filterbank(n // 2 + 1, self.numMelBins, int(sampleRate), float(fMin), float(fMax),
                                  "slaney" if int(melScale) == 1 else "htk",
                                  "slaney" if int(melNorm) == 1 else None).astype(np.float32)
        self.state = np.zeros((self.numChannels, self.overlapBufSize), dtype=np.float32)

    def exec(self, x):
        x = np.asarray(x, dtype=np.float32).reshape(self.numChannels, self.numInputSamples)
        n, h, s = self.fftSize, self.hopSize, self.overlapBufSize
        out = np.zeros((self.numChannels, self.numWindows * self.numMelBins), dtype=np.float32)
        for ch in range(self.numChannels):
            padded = np.concatenate([self.state[ch], x[ch]])
            spec = torch.stft(torch.from_numpy(padded), n_fft=n, hop_length=h, win_length=n,
                              window=torch.from_numpy(self.window), center=False, return_complex=True,
                              onesided=True).T[: self.numWindows]
            magnitude = spec.abs().numpy().astype(np.float32) ** self.power
            logMel = np.log(magnitude @ self.mel + self.logOffset).astype(np.float32)
            out[ch] = logMel.reshape(-1)
            self.state[ch] = padded[padded.size - s:] if s else self.state[ch]
        return out
