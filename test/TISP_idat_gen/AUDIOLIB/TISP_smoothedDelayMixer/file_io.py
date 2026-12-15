# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

import os

_ATTR = '__attribute__((section(".staticData"))) static '


def _open_array(f, cType, name):
    decl = "%s %s[]=\n" % (cType, name)
    f.write("#ifdef WIN32\n" + decl + "#else\n" + _ATTR + decl + "#endif\n{\n")


def _write_frames(f, buff, numChannels, testCase):
    """Writes buff frame by frame in the kernel layout, packed (no row padding)."""
    numSamples = testCase["numSamples"]
    for frame in range(testCase["numBlocks"]):
        print("\t// Frame: ", frame, file=f)
        if testCase["interleave"]:
            for y in range(frame * numSamples, (frame + 1) * numSamples):
                print(", ".join(repr(float(v)) for v in buff[y, :]), end=",\n", file=f)
        else:
            for ch in range(numChannels):
                row = buff[ch, frame * numSamples : (frame + 1) * numSamples]
                print(", ".join(repr(float(v)) for v in row), end=",\n", file=f)


def _write_values(f, cType, name, values, fmt):
    _open_array(f, cType, name)
    f.write(", ".join(fmt(v) for v in values))
    f.write("\n};\n\n")


def write_header_file(inBuff, initialDelay, targetDelay, initialGain, targetGain, outBuff, testCase, headerFileName,
                      outputDir=None):
    """initialDelay / initialGain may be None: the test then passes nullptr and the node uses its defaults."""
    testId = str(testCase["ID"])
    dType = testCase["dType"]
    if outputDir is None:
        here = os.path.dirname(os.path.abspath(__file__))
        outputDir = os.path.join(here, "../../../AUDIOLIB/TISP_smoothedDelayMixer/test_data/")
    os.makedirs(outputDir, exist_ok=True)

    def asDelay(v):
        return str(int(v))

    def asGain(v):
        return repr(float(v)) + "f"

    with open(os.path.join(outputDir, headerFileName), "w") as f:
        _open_array(f, dType, "staticRefInCase" + testId)
        _write_frames(f, inBuff, testCase["inChannels"], testCase)
        f.write("\n};\n\n")

        if initialDelay is not None:
            _write_values(f, "uint32_t", "staticInitialDelayCase" + testId, initialDelay, asDelay)
        _write_values(f, "uint32_t", "staticTargetDelayCase" + testId, targetDelay, asDelay)
        if initialGain is not None:
            _write_values(f, "float", "staticInitialGainCase" + testId, initialGain, asGain)
        _write_values(f, "float", "staticTargetGainCase" + testId, targetGain, asGain)

        _open_array(f, dType, "staticRefOutCase" + testId)
        _write_frames(f, outBuff, testCase["outChannels"], testCase)
        f.write("\n};\n\n")
