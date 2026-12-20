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


def write_header_file(in0, out, testCase, headerFileName):
    # in0 and out are already [numBlocks * rows, cols] in the node's layout, one packed block after the other
    testId = testCase["ID"]
    dType = testCase["dType"]

    attributesIn0 = '__attribute__((section(".staticData"))) static '
    attributesOut = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../DSPLIB/TISP_blockSizeConverter/test_data/"

    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    with open(outputDir + headerFileName, "w") as f:
        write_attributes(
            f,
            attributesIn0,
            dType + " " + "staticRefIn0Case" + str(testId) + "[]=\n",
        )

        for dimY in range(0, in0.shape[0]):
            for dimX in range(0, in0.shape[1]):
                print(c_literal(in0[dimY, dimX], dType), file=f, end=", ")
            print(" ", file=f)

        f.write("\n};")
        f.write("\n\n")
        f.close()

    with open(outputDir + headerFileName, "a") as f:
        write_attributes(
            f,
            attributesOut,
            dType + " " + "staticRefOutCase" + str(testId) + "[]=\n",
        )

        for dimY in range(0, out.shape[0]):
            for dimX in range(0, out.shape[1]):
                print(c_literal(out[dimY, dimX], dType), file=f, end=", ")
            print(" ", file=f)

        f.write("\n};")
        f.write("\n\n")
        f.close()
