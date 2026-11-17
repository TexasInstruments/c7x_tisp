# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

from __future__ import print_function

import os

OUTPUT_DIR = "../../../AUDIOLIB/TISP_panning/test_data/"


def write_attributes(f, attributes, stringToWrite):
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


def write_frames(f, frames):
    """Write a list of 2D frames back to back, row by row (each frame contiguous)."""
    for frame in frames:
        for row in frame:
            for val in row:
                print("{:>2}".format(val), file=f, end=", ")
            print(" ", file=f)


def write_header_file(in_frames, out_frames, testCase, headerFileName):
    """Write the static mono input and reference output of one test case.

    Block n of the input (output) starts at element n * rows * cols of staticRefIn0CaseN
    (staticRefOutCaseN): blocks are stored one after another, each in its own memory layout.
    """
    testId = testCase["ID"]
    dType = testCase["dType"]
    attributes = '__attribute__((section(".staticData"))) static '

    if not os.path.exists(OUTPUT_DIR):
        os.makedirs(OUTPUT_DIR)

    with open(OUTPUT_DIR + headerFileName, "w") as f:
        write_attributes(f, attributes, dType + " " + "staticRefIn0Case" + str(testId) + "[]=\n")
        write_frames(f, in_frames)
        f.write("\n};")
        f.write("\n\n")

        write_attributes(f, attributes, dType + " " + "staticRefOutCase" + str(testId) + "[]=\n")
        write_frames(f, out_frames)
        f.write("\n};")
        f.write("\n\n")
