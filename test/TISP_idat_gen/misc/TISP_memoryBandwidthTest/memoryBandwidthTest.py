# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class MemoryBandwidthTest:
    """Reference model of the memoryBandwidthTest node (Audio Weaver MemoryLoading).

    The node has no input or output buffers. One ``exec`` call writes the
    block counter into words ``0 .. memSize - 1`` of the memory array,
    ``blockWriteCount`` times, then increments the 32-bit counter (it wraps).
    """

    def __init__(
        self,
        *,
        memSize,
        blockWriteCount=1,
        stateWidth=None,
        startCounter=0,
        fillPattern=0,
        **_,
    ):
        self.mem_size = int(memSize)
        self.block_write_count = int(blockWriteCount)
        state_width = self.mem_size if stateWidth is None else int(stateWidth)
        self.mem_array = np.full(state_width, int(fillPattern), dtype=np.uint32)
        self.block_counter = int(startCounter) & 0xFFFFFFFF

    def exec(self):
        """Run one block; returns (value in words 0 .. memSize - 1, block counter after the block)."""
        for _ in range(self.block_write_count):
            self.mem_array[: self.mem_size] = self.block_counter
        value = self.block_counter
        self.block_counter = (self.block_counter + 1) & 0xFFFFFFFF
        return value, self.block_counter
