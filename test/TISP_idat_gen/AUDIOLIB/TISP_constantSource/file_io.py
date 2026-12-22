# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

from __future__ import print_function

import os


# ===============================================================
# Helper: Platform-specific attribute writer
# ===============================================================
def write_attributes(f, attributes, stringToWrite):
    """Helper function to write platform-specific C attributes."""
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


# ===============================================================
# Write C Header File
# ===============================================================
def write_header_file(out, testCase, headerFileName):
    """Writes one frame of reference output to a C header file.

    The frame is the first block of the node output (control value of block 0).

    Args:
        out (numpy.ndarray): The frame of output samples (numSamples * numChannels long).
        testCase (dict): The dictionary of test case parameters.
        headerFileName (str): The name for the output .h file.
    """
    testId = testCase["ID"]
    frameLength = testCase["numSamples"] * testCase["numChannels"]

    attributesOut = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../AUDIOLIB/TISP_constantSource/test_data/"
    os.makedirs(outputDir, exist_ok=True)

    with open(outputDir + headerFileName, "w") as f:
        write_attributes(
            f,
            attributesOut,
            testCase["dType"] + " " + "staticRefOutCase" + str(testId) + f"[{frameLength}]=\n",
        )

        f.write(
            f"    /* {testCase['numChannels']} channels of {testCase['numSamples']} samples */\n"
        )

        # 8 samples per line
        for start in range(0, frameLength, 8):
            line = ", ".join(f"{x:}" for x in out[start : start + 8])
            f.write("    " + line + ",\n")

        f.write("};\n\n")
