# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class ConstantSource:
    """Reference model of the constantSource kernel.

    The kernel computes x = value (times control[0] when the control pin is used)
    once, in float32, and writes x to every output sample. One ``exec`` call
    produces one frame of ``num_channels * num_samples`` samples (channel-major).
    """

    def __init__(self, num_samples, num_channels, value, has_control, control_value):
        self.num_samples = num_samples
        self.num_channels = num_channels
        self.value = np.float32(value)
        self.has_control = has_control
        self.control_value = np.float32(control_value)

    def exec(self):
        x = self.value
        if self.has_control != 0:
            # One float32 multiply, rounded as the kernel does
            x = np.float32(x * self.control_value)
        return np.full(self.num_samples * self.num_channels, x, dtype=np.float32)
