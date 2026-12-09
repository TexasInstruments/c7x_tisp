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


def write_header_file(inp, types, knobs, out, testCase, headerFileName):
    testId = testCase["ID"]
    numChannels = testCase["numChannels"]
    dataSize = testCase["dataSize"]
    dType = testCase["dType"]
    numBlocks = testCase["numBlocks"]

    attributes = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../DSPLIB/TISP_parametricBiquadCascade/test_data/"

    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    with open(outputDir + headerFileName, "w") as f:
        write_attributes(f, attributes, dType + " " + "staticRefInCase" + str(testId) + "[]=\n")
        for dimY in range(0, dataSize * numBlocks):
            for dimX in range(0, numChannels):
                print("{:>2}".format(repr(float(inp[dimY, dimX]))), file=f, end=", ")
            print(" ", file=f)
        f.write("\n};")
        f.write("\n\n")

        write_attributes(f, attributes, "int32_t " + "staticRefTypeCase" + str(testId) + "[]=\n")
        for dimX in range(0, len(types)):
            print("{:>2}".format(int(types[dimX])), file=f, end=", ")
        f.write("\n};")
        f.write("\n\n")

        write_attributes(f, attributes, dType + " " + "staticRefKnobsCase" + str(testId) + "[]=\n")
        for dimX in range(0, len(knobs)):
            print("{:>2}".format(repr(float(knobs[dimX]))), file=f, end=", ")
        f.write("\n};")
        f.write("\n\n")

        write_attributes(f, attributes, dType + " " + "staticRefOutCase" + str(testId) + "[]=\n")
        for dimY in range(0, dataSize * numBlocks):
            for dimX in range(0, numChannels):
                print("{:>2}".format(repr(float(out[dimY, dimX]))), file=f, end=", ")
            print(" ", file=f)
        f.write("\n};")
        f.write("\n\n")
