"""
TISP Mixer model: the Mixer node reference and its coefficient generator.
"""

import numpy as np


def generate_random_coeffs(num_inputs, num_outputs, seed=None):
    """
    Generate random mixer coefficients.
    Returns: 1D array of length M*N
    """
    if seed is not None:
        np.random.seed(seed)

    total_coeffs = num_inputs * num_outputs
    coeffs = np.random.uniform(-1.0, 1.0, total_coeffs)

    return coeffs


class Mixer:
    """Model of the Mixer node: several inputs with their own channel counts mixed into num_out_channels outputs.

    One exec() call takes one array per input, in the node's layout: [num_samples, channels] when
    is_interleaved, else [channels, num_samples]. The inputs' channels are stacked in input order and
    pMixerCoeff is the [num_out_channels, total input channels] matrix, so
    output[n] = sum over m of pMixerCoeff[n][m] * input_channel[m].
    """

    def __init__(self, *, is_interleaved, num_out_channels, pMixerCoeff, **_):
        self.is_interleaved = bool(is_interleaved)
        self.numOutChannels = int(num_out_channels)
        self.coeffs = np.asarray(pMixerCoeff).reshape(self.numOutChannels, -1)

    def exec(self, *inputs):
        axis = 1 if self.is_interleaved else 0
        stacked = np.concatenate([np.asarray(x) for x in inputs], axis=axis)
        coeffs = self.coeffs.astype(stacked.dtype)
        # Interleaved is [samples, channels]: the product runs on the transposed stack
        return stacked @ coeffs.T if self.is_interleaved else coeffs @ stacked
