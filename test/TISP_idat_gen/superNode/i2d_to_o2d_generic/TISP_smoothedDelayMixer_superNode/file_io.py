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


def write_values(f, attributes, cType, name, values, fmt):
    write_attributes(f, attributes, cType + " " + name + "[]=\n")
    f.write(", ".join(fmt(v) for v in values))
    f.write("\n};\n\n")


def write_header_file(inBuff, initialDelay, targetDelay, initialGain, targetGain, outBuff, testCase, headerFileName):
    """initialDelay / initialGain may be None: the test then passes nullptr and the node uses its defaults."""
    testId = str(testCase["ID"])
    dType = testCase["dType"]

    attributes = '__attribute__((section(".staticData"))) static '
    outputDir = os.path.join(
        os.path.dirname(os.path.abspath(__file__)),
        "../../../../superNode/i2d_to_o2d_generic/TISP_smoothedDelayMixer_superNode/test_data/",
    )
    os.makedirs(outputDir, exist_ok=True)

    def asDelay(v):
        return str(int(v))

    def asGain(v):
        return repr(float(v)) + "f"

    with open(os.path.join(outputDir, headerFileName), "w") as f:
        # The supernode test reads each buffer as one whole image, rows in memory layout
        write_attributes(f, attributes, dType + " staticRefInCase" + testId + "[]=\n")
        print("\t// Frame: ", 0, file=f)
        for y in range(inBuff.shape[0]):
            print(", ".join(repr(float(v)) for v in inBuff[y, :]), end=",\n", file=f)
        f.write("\n};\n\n")

        if initialDelay is not None:
            write_values(f, attributes, "uint32_t", "staticInitialDelayCase" + testId, initialDelay, asDelay)
        write_values(f, attributes, "uint32_t", "staticTargetDelayCase" + testId, targetDelay, asDelay)
        if initialGain is not None:
            write_values(f, attributes, "float", "staticInitialGainCase" + testId, initialGain, asGain)
        write_values(f, attributes, "float", "staticTargetGainCase" + testId, targetGain, asGain)

        write_attributes(f, attributes, dType + " staticRefOutCase" + testId + "[]=\n")
        print("\t// Frame: ", 0, file=f)
        for y in range(outBuff.shape[0]):
            print(", ".join(repr(float(v)) for v in outBuff[y, :]), end=",\n", file=f)
        f.write("\n};\n\n")
