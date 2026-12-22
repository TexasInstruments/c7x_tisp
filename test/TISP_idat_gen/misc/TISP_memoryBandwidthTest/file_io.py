from __future__ import print_function
from subprocess import call
from sys import platform

import sys
import numpy as np
import csv
import os


def write_attributes(f, attributes, stringToWrite):
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


def write_header_file(out, testCase, headerFileName):
    testId = testCase["ID"]

    attributesOut = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../misc/TISP_memoryBandwidthTest/test_data/"

    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    with open(outputDir + headerFileName, "w") as f:
        write_attributes(
            f,
            attributesOut,
            "uint32_t " + "staticRefOutCase" + str(testId) + "[]=\n",
        )
        # one row per block: the value in words 0 .. memSize - 1, then the block counter
        for dimY in range(0, out.shape[0]):
            for dimX in range(0, out.shape[1]):
                print("{}U".format(out[dimY, dimX]), file=f, end=", ")
            print(" ", file=f)

        f.write("\n};")
        f.write("\n\n")
        f.close()
