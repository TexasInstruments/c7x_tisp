# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

from __future__ import print_function

import os

OUTPUT_DIR = "../../../../superNode/i2d_to_o2d_generic/TISP_panning_superNode/test_data/"


def write_attributes(f, attributes, stringToWrite):
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


def write_matrix(f, mat):
    """Write a 2D array row by row (memory layout, dense)."""
    for row in mat:
        for val in row:
            print("{:>2}".format(val), file=f, end=", ")
        print(" ", file=f)


def write_header_file(in0, out0, testCase, headerFileName):
    """Write the static mono input and reference output of one test case.

    Both arrays are dense and in memory layout: input (1, samples) and output (channels, samples) when planar,
    input (samples, 1) and output (samples, channels) when interleaved.
    """
    testId = testCase["ID"]
    dType = testCase["dType"]

    attributes = '__attribute__((section(".staticData"))) static '

    if not os.path.exists(OUTPUT_DIR):
        os.makedirs(OUTPUT_DIR)

    with open(OUTPUT_DIR + headerFileName, "w") as f:
        write_attributes(f, attributes, dType + " " + "staticRefInCase" + str(testId) + "[]=\n")
        write_matrix(f, in0)
        f.write("\n};")
        f.write("\n\n")

        write_attributes(f, attributes, dType + " " + "staticRefOutCase" + str(testId) + "[]=\n")
        write_matrix(f, out0)
        f.write("\n};")
        f.write("\n\n")
