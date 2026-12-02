# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import os

_ATTR = '__attribute__((section(".staticData"))) static '


def _open_array(f, cType, name):
    decl = "%s %s[]=\n" % (cType, name)
    f.write("#ifdef WIN32\n" + decl + "#else\n" + _ATTR + decl + "#endif\n{\n")


def _write_frames(f, buff, testCase):
    """Writes buff frame by frame in the kernel layout, packed (no row padding)."""
    numSamples = testCase["numSamples"]
    numChannels = testCase["numChannels"]
    for frame in range(testCase["numBlocks"]):
        print("\t// Frame: ", frame, file=f)
        if testCase["interleave"]:
            for y in range(frame * numSamples, (frame + 1) * numSamples):
                print(", ".join(repr(float(v)) for v in buff[y, :]), end=",\n", file=f)
        else:
            for ch in range(numChannels):
                row = buff[ch, frame * numSamples : (frame + 1) * numSamples]
                print(", ".join(repr(float(v)) for v in row), end=",\n", file=f)


def _write_delays(f, name, delays):
    """float32 delays (ms) become a float array, others a uint32_t array (samples)."""
    if delays.dtype == "float32":
        _open_array(f, "float", name)
        f.write(", ".join(repr(float(v)) + "f" for v in delays))
    else:
        _open_array(f, "uint32_t", name)
        f.write(", ".join(str(int(v)) for v in delays))
    f.write("\n};\n\n")


def write_header_file(inBuff, initialDelay, targetDelay, outBuff, testCase, headerFileName, outputDir=None):
    testId = str(testCase["ID"])
    dType = testCase["dType"]
    if outputDir is None:
        here = os.path.dirname(os.path.abspath(__file__))
        outputDir = os.path.join(here, "../../../AUDIOLIB/TISP_smoothedDelayNChannel/test_data/")
    os.makedirs(outputDir, exist_ok=True)

    with open(os.path.join(outputDir, headerFileName), "w") as f:
        _open_array(f, dType, "staticRefInCase" + testId)
        _write_frames(f, inBuff, testCase)
        f.write("\n};\n\n")

        for name, delays in (("staticInitialDelayCase", initialDelay), ("staticTargetDelayCase", targetDelay)):
            _write_delays(f, name + testId, delays)

        _open_array(f, dType, "staticRefOutCase" + testId)
        _write_frames(f, outBuff, testCase)
        f.write("\n};\n\n")
