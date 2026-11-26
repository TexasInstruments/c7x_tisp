# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import numpy as np


class IntegerToBitField:
    """Reference model of the integerToBitField kernel.

    Every integer is expanded into its numBits least significant bits (two's complement for signed types);
    bitOrder 0 writes the most significant bit first, 1 the least significant bit first.
    """

    TYPES = {
        "int8_t": (np.int8, 8),
        "int16_t": (np.int16, 16),
        "int32_t": (np.int32, 32),
        "int64_t": (np.int64, 64),
        "uint8_t": (np.uint8, 8),
        "uint16_t": (np.uint16, 16),
        "uint32_t": (np.uint32, 32),
        "uint64_t": (np.uint64, 64),
    }

    def __init__(self, *, dType, numBits, bitOrder, **_):
        if dType not in self.TYPES:
            raise ValueError("Unsupported dType %s (integer types only)" % dType)
        self.dType = dType
        self.npType, self.typeBits = self.TYPES[dType]
        if numBits < 1 or numBits > self.typeBits:
            raise ValueError("numBits=%d is invalid for %s (must be 1..%d)" % (numBits, dType, self.typeBits))
        if bitOrder not in (0, 1):
            raise ValueError("bitOrder must be 0 (MSB first) or 1 (LSB first)")
        self.numBits = numBits
        self.bitOrder = bitOrder
        self.isSigned = dType[0] != "u"
        self.outNpType = np.int8 if self.isSigned else np.uint8
        if self.isSigned:
            self.minVal = -(1 << (numBits - 1))
            self.maxVal = (1 << (numBits - 1)) - 1
        else:
            self.minVal = 0
            self.maxVal = (1 << numBits) - 1

    def generate_inputs(self, shape):
        """Random input of the given 2D shape, representable in numBits bits (test-data only)."""
        data = np.random.default_rng().integers(
            low=self.minVal, high=self.maxVal, size=shape, dtype=self.npType, endpoint=True
        )
        # exercise the range limits
        data[0, 0] = self.minVal
        if shape[1] > 1:
            data[0, 1] = self.maxVal
        return data

    def exec(self, data):
        """Expand every integer into numBits bits: (H, W) -> (H, W * numBits)."""
        height, width = data.shape
        # two's complement bit pattern as unsigned 64 bit
        u = data.astype(self.npType).astype(np.uint64)
        if self.bitOrder == 0:
            shifts = np.arange(self.numBits - 1, -1, -1, dtype=np.uint64)
        else:
            shifts = np.arange(0, self.numBits, dtype=np.uint64)
        bits = (u[:, :, None] >> shifts[None, None, :]) & np.uint64(1)
        return bits.reshape(height, width * self.numBits).astype(self.outNpType)
