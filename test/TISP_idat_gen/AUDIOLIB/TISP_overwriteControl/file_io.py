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


def fmt(x, isInt):
    """One array element as a C literal"""
    if isInt:
        x = int(x)
        return "(-2147483647-1)" if x == -2147483648 else str(x)
    x = float(np.float32(x))
    if np.isnan(x):
        return "NAN"
    if np.isinf(x):
        return "INFINITY" if x > 0 else "-INFINITY"
    return repr(x) + "f"


def write_array(f, attributes, declaration, data, isInt, perRow):
    """One static array, perRow elements per line"""
    write_attributes(f, attributes, declaration)
    flat = np.asarray(data).reshape(-1)
    for i, x in enumerate(flat):
        print(fmt(x, isInt), file=f, end=", ")
        if (i + 1) % perRow == 0:
            print(" ", file=f)
    f.write("\n};")
    f.write("\n\n")


def write_header_file(in0, flags, values, out, testCase, headerFileName):
    """in0 and out: [numBlocks * rows, cols] in the layout of the buffers; flags: int32 [initial, update];
    values: float32 [initial, update]"""
    testId = testCase["ID"]
    dType = testCase["dType"]
    isInt = dType[0] == "i"
    attributes = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../AUDIOLIB/TISP_overwriteControl/test_data/"
    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    cols = in0.shape[1]
    with open(outputDir + headerFileName, "w") as f:
        write_array(f, attributes, dType + " staticRefIn0Case" + str(testId) + "[]=\n", in0, isInt, cols)
        write_array(f, attributes, "int32_t staticRefIn1Case" + str(testId) + "[]=\n", flags, True, 16)
        write_array(f, attributes, "float staticRefIn2Case" + str(testId) + "[]=\n", values, False, 8)
        write_array(f, attributes, dType + " staticRefOutCase" + str(testId) + "[]=\n", out, isInt, cols)
