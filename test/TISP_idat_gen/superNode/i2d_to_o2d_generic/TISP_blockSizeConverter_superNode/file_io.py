# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

from __future__ import print_function

import numpy as np
import os


def write_attributes(f, attributes, stringToWrite):
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


def c_literal(value, dType):
    """Format one array element as a C literal."""
    if dType == "uint64_t":
        return str(int(value)) + "ULL"
    if dType == "int64_t" and value == np.iinfo(np.int64).min:
        return "(-9223372036854775807LL - 1)"
    if dType == "int32_t" and value == np.iinfo(np.int32).min:
        return "(-2147483647 - 1)"
    if dType == "uint32_t":
        return str(int(value)) + "U"
    return "{:>2}".format(value)


def write_matrix(f, mat, dType):
    """Write a 2D array row by row (memory layout, dense)."""
    for row in mat:
        for val in row:
            print(c_literal(val, dType), file=f, end=", ")
        print(" ", file=f)


def write_header_file(in0, out0, testCase, headerFileName):
    """Write the static input and reference output of one test case.

    Both arrays are dense and in memory layout: (channels, samples) when planar, (samples, channels) when
    interleaved.
    """
    testId = testCase["ID"]
    dType = testCase["dType"]

    attributes = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../../superNode/i2d_to_o2d_generic/TISP_blockSizeConverter_superNode/test_data/"

    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    with open(outputDir + headerFileName, "w") as f:
        write_attributes(f, attributes, dType + " " + "staticRefInCase" + str(testId) + "[]=\n")
        write_matrix(f, in0, dType)
        f.write("\n};")
        f.write("\n\n")

        write_attributes(f, attributes, dType + " " + "staticRefOutCase" + str(testId) + "[]=\n")
        write_matrix(f, out0, dType)
        f.write("\n};")
        f.write("\n\n")
