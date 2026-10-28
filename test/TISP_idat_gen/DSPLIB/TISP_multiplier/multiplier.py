# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

"""
Multiplier reference model

Numpy reference for DSPLIB_multiplier. Three modes, selected from oneChannelOutput and the channel counts:

- collapse (oneChannelOutput = 1): product of every channel of every input, one output channel
- AGC (oneChannelOutput = 0, two inputs, first input mono): out[c] = in0[0] * in1[c]
- channel-wise product (oneChannelOutput = 0 otherwise): out[c] = prod_i in_i[c]

The AGC rule is an assumption, see the kernel header.
"""

import numpy as np
from typing import List


def get_out_channels(in_channels_list: List[int], one_channel_output: bool) -> int:
    """Number of output channels the kernel produces for the given input channel counts."""
    if one_channel_output:
        return 1
    if len(in_channels_list) == 2 and in_channels_list[0] == 1:
        return in_channels_list[1]
    return in_channels_list[0]


def multiplier(
    individual_inputs: List[np.ndarray],
    is_interleave: bool,
    one_channel_output: bool,
) -> np.ndarray:
    """
    Reference output of the kernel.

    Args:
        individual_inputs: one array per input.
                           - is_interleave=True:  shape (samples, channels)
                           - is_interleave=False: shape (channels, samples)
        is_interleave: layout of all inputs and of the output
        one_channel_output: collapse mode flag

    Returns:
        Output array in the same layout as the inputs (float64 accumulation, cast back to the input dtype).
    """
    if len(individual_inputs) == 0:
        raise ValueError("At least one input buffer is required")

    dtype = individual_inputs[0].dtype
    # work in planar (channels, samples), accumulate in float64
    planar = [(x.T if is_interleave else x).astype(np.float64) for x in individual_inputs]
    in_channels = [p.shape[0] for p in planar]

    if one_channel_output:
        out = np.ones((1, planar[0].shape[1]), dtype=np.float64)
        for p in planar:
            out[0] *= np.prod(p, axis=0)
    elif len(planar) == 2 and in_channels[0] == 1:
        out = planar[0][0][np.newaxis, :] * planar[1]
    else:
        if any(c != in_channels[0] for c in in_channels):
            raise ValueError("channel counts must match for a channel-wise product")
        out = planar[0].copy()
        for p in planar[1:]:
            out *= p

    out = out.astype(dtype)
    return out.T if is_interleave else out


def generate_inputs(
    in_channels_list: List[int],
    num_samples: int,
    dtype: str,
    is_interleave: bool,
    min_val: float = -2.0,
    max_val: float = 2.0,
    seed: int = None,
) -> List[np.ndarray]:
    """Random input buffers, one per entry of in_channels_list, in the storage layout of the kernel."""
    if seed is not None:
        np.random.seed(seed)

    np_dtype = np.float32 if dtype.startswith("f") else np.float64

    individual_inputs = []
    for num_ch in in_channels_list:
        shape = (num_samples, num_ch) if is_interleave else (num_ch, num_samples)
        individual_inputs.append(
            np.random.uniform(low=min_val, high=max_val, size=shape).astype(np_dtype)
        )
    return individual_inputs
