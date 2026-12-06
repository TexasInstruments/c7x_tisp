# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

from __future__ import print_function

import os


def write_attributes(f, attributes, stringToWrite):
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


def write_header_file(inBuff, initialDelay, targetDelay, outBuff, testCase, headerFileName):
    testId = str(testCase["ID"])
    dType = testCase["dType"]
    numChannels = testCase["numChannels"]
    numSamples = testCase["numSamples"]
    interleave = testCase["interleave"]

    attributes = '__attribute__((section(".staticData"))) static '
    outputDir = os.path.join(
        os.path.dirname(os.path.abspath(__file__)),
        "../../../../superNode/i2d_to_o2d/TISP_smoothedDelayNChannel_superNode/test_data/",
    )
    os.makedirs(outputDir, exist_ok=True)

    with open(os.path.join(outputDir, headerFileName), "w") as f:
        # The supernode test reads each buffer as one whole image
        write_attributes(f, attributes, dType + " staticRefInCase" + testId + "[]=\n")
        print("\t// Frame: ", 0, file=f)
        numRows = numSamples if interleave else numChannels
        for y in range(numRows):
            print(", ".join(repr(float(v)) for v in inBuff[y, :]), end=",\n", file=f)
        f.write("\n};\n\n")

        # float32 delays are ms, uint32 delays are samples: the node reads the type delayUnit names
        for name, delays in (("staticInitialDelayCase", initialDelay), ("staticTargetDelayCase", targetDelay)):
            if delays.dtype == "float32":
                write_attributes(f, attributes, "float " + name + testId + "[]=\n")
                f.write(", ".join(repr(float(v)) + "f" for v in delays))
            else:
                write_attributes(f, attributes, "uint32_t " + name + testId + "[]=\n")
                f.write(", ".join(str(int(v)) for v in delays))
            f.write("\n};\n\n")

        write_attributes(f, attributes, dType + " staticRefOutCase" + testId + "[]=\n")
        print("\t// Frame: ", 0, file=f)
        for y in range(numRows):
            print(", ".join(repr(float(v)) for v in outBuff[y, :]), end=",\n", file=f)
        f.write("\n};\n\n")
