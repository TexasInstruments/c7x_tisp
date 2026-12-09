# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import os

import numpy as np

OUTPUT_DIR = "../../../../superNode/i2d_to_o2d/TISP_numericExceptionHandler_superNode/test_data/"
SECTION = '__attribute__((section(".staticData"))) static '


def fmt(value, dType):
    """C literal of one sample; NaN/Inf use the <math.h> macros."""
    v = float(value)
    if np.isnan(v):
        return "NAN"
    if np.isinf(v):
        return "INFINITY" if v > 0 else "-INFINITY"
    if v == 0.0 and np.signbit(v):
        return "-0.0"  # "-0" would be the integer 0
    return "{:.9g}".format(v) if dType == "float" else "{:.17g}".format(v)


def write_array(f, name, dType, data, rows, cols):
    f.write("#ifdef WIN32\n%s %s[]=\n#else\n%s%s %s[]=\n#endif\n{\n" % (dType, name, SECTION, dType, name))
    for y in range(rows):
        f.write(", ".join(fmt(data[y, x], dType) for x in range(cols)) + ", \n")
    f.write("};\n\n")


def write_header_file(in0, out, testCase, headerFileName):
    testId, dType = testCase["ID"], testCase["dType"]
    rows, cols = testCase["heightIn"], testCase["widthIn"]
    os.makedirs(OUTPUT_DIR, exist_ok=True)
    with open(OUTPUT_DIR + headerFileName, "w") as f:
        write_array(f, "staticRefInCase" + str(testId), dType, in0, rows, cols)
        write_array(f, "staticRefOutCase" + str(testId), dType, out, rows, cols)
