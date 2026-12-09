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


def write_array(f, attributes, ctype, name, values, rowLength):
    write_attributes(f, attributes, ctype + " " + name + "[]=\n")
    for idx in range(0, len(values)):
        value = values[idx]
        text = repr(float(value)) if ctype != "int32_t" else str(int(value))
        print("{:>2}".format(text), file=f, end=", ")
        if (idx + 1) % rowLength == 0:
            print(" ", file=f)
    f.write("\n};")
    f.write("\n\n")


def write_header_file(inp, types, knobs, out, testCase, headerFileName):
    testId = str(testCase["ID"])
    dType = testCase["dType"]
    numChannels = testCase["heightIn"]

    attributes = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../../superNode/i2d_to_o2d/TISP_parametricBiquadCascade_superNode/test_data/"

    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    with open(outputDir + headerFileName, "w") as f:
        write_array(f, attributes, dType, "staticRefInCase" + testId, inp.ravel(), inp.shape[1])
        write_array(f, attributes, "int32_t", "staticRefTypeCase" + testId, types, 16)
        write_array(f, attributes, dType, "staticRefKnobsCase" + testId, knobs, 16)
        write_array(f, attributes, dType, "staticRefOutCase" + testId, out.ravel(), numChannels)
