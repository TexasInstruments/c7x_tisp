# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

from subprocess import call
from sys import platform

import os

OUTPUT_DIR = "../../../DSPLIB/TISP_cascadeBiquadHighPrecision/test_data/"

ATTR_DATA = '__attribute__((section(".staticData"))) static '


def write_array(f, dataType, name, rows):
    """Write a 2D iterable as a flat C array, one row per line."""
    f.write("#ifdef WIN32\n")
    f.write("%s %s[] =\n" % (dataType, name))
    f.write("#else\n")
    f.write("%s%s %s[] =\n" % (ATTR_DATA, dataType, name))
    f.write("#endif\n")
    f.write("{\n")
    for row in rows:
        for val in row:
            f.write("%s, " % repr(float(val)))
        f.write("\n")
    f.write("};\n\n")


def write_header_file(arrays, testCase, headerFileName):
    """Write the static reference data of a test case.

    Args:
        arrays (list): (name, 2D array or None[, C data type]) tuples, None entries are skipped,
            the data type defaults to the one of the test case
        testCase (dict): Test case parameters
        headerFileName (str): Name of the header file
    """
    dataType = testCase["dataType"]

    if not os.path.exists(OUTPUT_DIR):
        os.mkdir(OUTPUT_DIR)

    with open(OUTPUT_DIR + headerFileName, "w") as f:
        for entry in arrays:
            name, data = entry[0], entry[1]
            if data is not None:
                write_array(f, entry[2] if len(entry) > 2 else dataType, name + "Case" + str(testCase["ID"]), data)

    if platform == "linux" or platform == "linux2":
        call(["indent", "-nut", "-i3", "-l100", OUTPUT_DIR + headerFileName])
        call(["rm", "-f", OUTPUT_DIR + headerFileName + "~"])
