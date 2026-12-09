# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: Apache-2.0

import os

import numpy as np

OUTPUT_DIR = "../../../AUDIOLIB/TISP_effectBlend/test_data/"
ATTRIBUTES = '__attribute__((section(".staticData"))) static '


def _write_array(f, cType, name, data, testCase):
    """Write one block-major array as a C definition, one buffer row per line."""
    inSamples = testCase["inSamples"]
    inChannels = testCase["inChannels"]
    isInterleave = testCase["isInterleave"]
    numBlocks = testCase["numBlocks"]
    rowLength = inChannels if isInterleave else inSamples
    rowsPerBlock = inSamples if isInterleave else inChannels
    fmt = "{:.9e}f" if np.asarray(data).dtype == np.float32 else "{:.17e}"
    declaration = f"{cType} {name}[{len(data)}] =\n"

    f.write("#ifdef WIN32\n")
    f.write(declaration)
    f.write("#else\n")
    f.write(ATTRIBUTES + declaration)
    f.write("#endif\n")
    f.write("{\n")
    for block in range(numBlocks):
        for row in range(rowsPerBlock):
            start = (block * rowsPerBlock + row) * rowLength
            line = ", ".join(fmt.format(x) for x in data[start : start + rowLength])
            f.write(f"    {line},\n")
    f.write("};\n\n")


def write_header_file(dry, wet, out, testCase, headerFileName):
    """Write the dry input, wet input and expected output of one test case to a C header file.

    Args:
        dry (np.ndarray): Flattened dry input, block-major, in the buffer layout.
        wet (np.ndarray): Flattened wet input, block-major, in the buffer layout.
        out (np.ndarray): Flattened expected output, block-major, in the buffer layout.
        testCase (dict): Test case parameters.
        headerFileName (str): Name of the header file to write.
    """
    testId = testCase["ID"]
    cType = testCase["dType"]

    os.makedirs(OUTPUT_DIR, exist_ok=True)

    with open(os.path.join(OUTPUT_DIR, headerFileName), "w") as f:
        _write_array(f, cType, f"staticRefIn0Case{testId}", dry, testCase)
        _write_array(f, cType, f"staticRefIn1Case{testId}", wet, testCase)
        _write_array(f, cType, f"staticRefOutCase{testId}", out, testCase)
