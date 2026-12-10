from __future__ import print_function

import os


def write_attributes(f, attributes, stringToWrite):
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


def write_array(f, array, dType, name):
    attributes = '__attribute__((section(".staticData"))) static '
    write_attributes(f, attributes, dType + " " + name + "[]=\n")
    for dimY in range(0, array.shape[0]):
        for dimX in range(0, array.shape[1]):
            print("{:>2}".format(array[dimY, dimX]), file=f, end=", ")
        print(" ", file=f)
    f.write("\n};")
    f.write("\n\n")


def write_header_file(in0, trig, out, testCase, headerFileName):
    testId = str(testCase["ID"])
    dType = testCase["dType"]

    outputDir = "../../../../superNode/i2d_i2d_to_o2d/TISP_sampleAndHold_superNode/test_data/"

    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    with open(outputDir + headerFileName, "w") as f:
        write_array(f, in0, dType, "staticRefIn0Case" + testId)
        write_array(f, trig, str(trig.dtype) + "_t", "staticRefIn1Case" + testId)
        write_array(f, out, dType, "staticRefOutCase" + testId)
