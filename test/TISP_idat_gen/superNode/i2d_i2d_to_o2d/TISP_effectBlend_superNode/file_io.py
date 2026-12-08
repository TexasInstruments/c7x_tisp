# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: Apache-2.0

import os

import numpy as np

OUTPUT_DIR = "../../../../superNode/i2d_i2d_to_o2d/TISP_effectBlend_superNode/test_data/"
ATTRIBUTES = '__attribute__((section(".staticData"))) static '


def _write_array(f, cType, name, data):
    """Write a 2D array (rows of the DDR buffer) as a C definition, one row per line."""
    fmt = "{:.9e}f" if data.dtype == np.float32 else "{:.17e}"
    declaration = f"{cType} {name}[{data.size}] =\n"

    f.write("#ifdef WIN32\n")
    f.write(declaration)
    f.write("#else\n")
    f.write(ATTRIBUTES + declaration)
    f.write("#endif\n")
    f.write("{\n")
    for row in data:
        f.write("    " + ", ".join(fmt.format(x) for x in row) + ",\n")
    f.write("};\n\n")


def write_header_file(dry, wet, out, testCase, headerFileName):
    """Write the dry input, wet input and expected output of one test case to a C header file.

    Args:
        dry (np.ndarray): Dry input, shape (heightIn, widthIn), as laid out in DDR.
        wet (np.ndarray): Wet input, shape (heightIn, widthIn), as laid out in DDR.
        out (np.ndarray): Expected output, shape (heightIn, widthIn).
        testCase (dict): Test case parameters.
        headerFileName (str): Name of the header file to write.
    """
    testId = testCase["ID"]
    cType = testCase["dType"]

    os.makedirs(OUTPUT_DIR, exist_ok=True)

    with open(os.path.join(OUTPUT_DIR, headerFileName), "w") as f:
        _write_array(f, cType, f"staticRefIn0Case{testId}", dry)
        _write_array(f, cType, f"staticRefIn1Case{testId}", wet)
        _write_array(f, cType, f"staticRefOutCase{testId}", out)
