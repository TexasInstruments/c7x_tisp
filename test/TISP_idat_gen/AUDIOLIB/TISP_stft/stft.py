import numpy as np
import torch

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


# Maps CSV windowType string to TISP::WindowType enum uint32_t value
WINDOW_TYPE_ENUM = {
    "rectangular": 0,
    "hann": 1,
    "hamming": 2,
    "blackman": 3,
    "blackman_harris": 4,
    "bartlett": 5,
    "sqrt(hann)": 6,
}


def generate_window(window_type_str, window_length, periodic=True):
    """Generate a window as a float32 numpy array.

    Uses the same formulas as TISP::windowGen().  periodic=True selects the
    DFT-even form (denominator N, matching torch.*_window(periodic=True));
    periodic=False selects the symmetric form
    (denominator N-1, matching torch.*_window(periodic=False)).
    Bartlett is always symmetric (matches torch.bartlett_window) and ignores periodic.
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

    Mirrors how the C side builds pWindow:
      "center" -> pad_left = (fft_size - window_length) // 2  (PyTorch / TISP::windowGen
                  center-padded overload; what torch.stft does for win_length < n_fft)
      "left"   -> pad_left = 0  (zeros on the right; DCCRN ConvSTFT convention,
                  i.e. memset + single-size windowGen on the C side)
    Returns a float32 array of length fft_size.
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


def stft_reference_torch(signal, window_np, fft_size, window_length, hop_size, num_input_samples,
                         onesided, align="center"):
    """
    Compute STFT reference using torch.stft on zero-state + input signal.

    Prepends zeros[overlapBufSize] to match the TISP streaming model where
    the first exec() call starts with zero-initialized state.  Supports
    multi-block signals: when len(signal) == numBlocks * num_input_samples,
    the output contains numBlocks * numWindows frames (equivalent to
    streaming block-by-block with state carry-over).

    Args:
        signal: input samples as numpy float32 array [numBlocks * num_input_samples]
        window_np: analysis window as numpy float32 array [window_length]
        fft_size: FFT length
        window_length: analysis window length (<= fft_size)
        hop_size: hop size
        num_input_samples: single-block input size F (for overlap computation)
        onesided: if True, output N/2+1 bins; else N bins

    Returns:
        output: complex interleaved floats as numpy float32 array
    """
    n = fft_size
    h = hop_size
    f = num_input_samples

    # unconsumed-tail overlap model (based on single-block F)
    firstFrameWindows = (f - n) // h + 1
    overlapBufSize = f - firstFrameWindows * h

    # prepend zeros to match zero-initialized state
    padded = np.concatenate([np.zeros(overlapBufSize, dtype=np.float32), signal])

    sig_t = torch.from_numpy(padded)

    if align == "left":
        # left-aligned: build the full fft_size window ourselves and pass
        # win_length = fft_size so torch applies it verbatim (no centering)
        win_t       = torch.from_numpy(place_window(window_np, fft_size, "left"))
        win_len_arg = fft_size
    else:
        # center: torch.stft center-pads win_length < n_fft (matches windowGen center overload)
        win_t       = torch.from_numpy(window_np)
        win_len_arg = window_length

    result = torch.stft(
        sig_t,
        n_fft=fft_size,
        hop_length=hop_size,
        win_length=win_len_arg,
        window=win_t,
        center=False,
        return_complex=True,
        onesided=onesided,
    )

    # result shape: (num_bins, num_frames)
    # transpose to (num_frames, num_bins) for interleaving
    result = result.T

    # interleave real and imaginary parts to flat float32
    resultNp = result.numpy()
    totalFrames = resultNp.shape[0]

    if onesided:
        outBins = n + 2  # (N/2+1) complex pairs = N+2 floats
    else:
        outBins = 2 * n  # N complex pairs = 2*N floats

    output = np.zeros(totalFrames * outBins, dtype=np.float32)
    for frameIdx in range(totalFrames):
        for binIdx in range(resultNp.shape[1]):
            output[frameIdx * outBins + 2 * binIdx] = resultNp[frameIdx, binIdx].real
            output[frameIdx * outBins + 2 * binIdx + 1] = resultNp[
                frameIdx, binIdx
            ].imag

    return output


# TISP::WindowType value -> WINDOW_TYPE_ENUM key
_WINDOW_TYPE_NAMES = {v: k for k, v in WINDOW_TYPE_ENUM.items()}


class Stft:
    """Streaming model of the Stft node: one exec() call is one block, [num_channels, num_input_samples] planar.

    The unconsumed tail of each block is kept for the next call (zero at the start). A call returns
    [num_channels, numWindows * outBins] complex-interleaved (re, im) frames.
    """

    def __init__(self, *, num_channels, num_input_samples, fftSize, hopSize, onesided=1, windowType=1,
                 windowLength=0, windowAlign=0, windowPeriodic=1, **_):
        self.numChannels = int(num_channels)
        self.numInputSamples = int(num_input_samples)
        self.fftSize = int(fftSize)
        self.hopSize = int(hopSize)
        self.onesided = bool(onesided)
        n, h, f = self.fftSize, self.hopSize, self.numInputSamples
        self.overlapBufSize = f - ((f - n) // h + 1) * h if f >= n else n - h
        self.numWindows = (self.overlapBufSize + f - n) // h + 1
        self.outBins = n + 2 if self.onesided else 2 * n
        wl = int(windowLength) or n
        kind = _WINDOW_TYPE_NAMES[int(windowType)]
        self.window = place_window(generate_window(kind, wl, bool(windowPeriodic)), n,
                                   "left" if int(windowAlign) == 1 else "center")
        self.state = np.zeros((self.numChannels, self.overlapBufSize), dtype=np.float32)

    def exec(self, x):
        x = np.asarray(x, dtype=np.float32).reshape(self.numChannels, self.numInputSamples)
        n, h, s = self.fftSize, self.hopSize, self.overlapBufSize
        out = np.zeros((self.numChannels, self.numWindows * self.outBins), dtype=np.float32)
        for ch in range(self.numChannels):
            padded = np.concatenate([self.state[ch], x[ch]])
            spec = torch.stft(torch.from_numpy(padded), n_fft=n, hop_length=h, win_length=n,
                              window=torch.from_numpy(self.window), center=False, return_complex=True,
                              onesided=self.onesided).T[: self.numWindows]
            out[ch] = torch.view_as_real(spec).reshape(-1).numpy()
            self.state[ch] = padded[padded.size - s:] if s else self.state[ch]
        return out
