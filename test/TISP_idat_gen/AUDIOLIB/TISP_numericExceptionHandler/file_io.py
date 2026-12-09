# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import os

import numpy as np

OUTPUT_DIR = "../../../AUDIOLIB/TISP_numericExceptionHandler/test_data/"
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
    """Write the input, the expected output and the expected replaced-sample count."""
    testId = testCase["ID"]
    dType = testCase["dType"]
    rows = testCase["inChannels"] * testCase["numBlocks"]
    cols = testCase["inSamples"]

    os.makedirs(OUTPUT_DIR, exist_ok=True)
    with open(OUTPUT_DIR + headerFileName, "w") as f:
        f.write("#include <math.h>\n#include <stdint.h>\n\n")
        write_array(f, "staticRefIn0Case" + str(testId), dType, in0, rows, cols)
        write_array(f, "staticRefOutCase" + str(testId), dType, out, rows, cols)
        f.write("static const uint32_t staticRefReplacedCountCase%s = %d;\n" % (testId, testCase["replacedCount"]))
