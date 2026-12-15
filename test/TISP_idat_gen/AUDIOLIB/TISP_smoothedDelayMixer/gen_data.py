# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

from __future__ import print_function
from subprocess import call
from sys import platform

import csv
import os
import sys

import numpy as np

script_dir = os.path.dirname(os.path.abspath(__file__))
sys.path.append(os.path.join(script_dir, "../../common"))

import TISP_utils
import file_io
from smoothedDelayMixer import SmoothedDelayMixer

KERNEL = "TISP_smoothedDelayMixer"

# Node defaults when the test passes a null pDelay / pGain (CSV cell left empty)
DEFAULT_DELAY = 0
DEFAULT_GAIN = 1.0


def parse_paths(testCase, name, isDelay):
    """Per-path values "v0,v1,..." with inChannels * outChannels entries, path m * inChannels + i.
    An empty initialDelay / initialGain cell returns None: the node is built with its defaults."""
    text = str(testCase[name]).strip()
    if text == "":
        if name in ("initialDelay", "initialGain"):
            return None
        raise ValueError("test ID %s: %s must not be empty" % (testCase["ID"], name))
    numPaths = testCase["inChannels"] * testCase["outChannels"]
    values = [int(v) if isDelay else float(v) for v in text.split(",")]
    if len(values) != numPaths:
        raise ValueError(
            "test ID %s: %s has %d values, inChannels * outChannels is %d" % (testCase["ID"], name, len(values), numPaths)
        )
    if isDelay and (min(values) < 0 or max(values) > testCase["maxDelay"]):
        raise ValueError("test ID %s: %s must lie in [0, maxDelay = %d]" % (testCase["ID"], name, testCase["maxDelay"]))
    # Gains are float in C for both data types
    return np.array(values, dtype=np.uint32 if isDelay else np.float32)


def gen_testCaseParams(idatFile, currPrm):
    testId = currPrm["ID"]
    dType = currPrm["dType"]

    if currPrm["testType"] == "STATIC":
        inputBuff = "staticRefInCase" + testId
        initialDelayBuff = "NULL" if currPrm["initialDelayArr"] is None else "staticInitialDelayCase" + testId
        targetDelayBuff = "staticTargetDelayCase" + testId
        initialGainBuff = "NULL" if currPrm["initialGainArr"] is None else "staticInitialGainCase" + testId
        targetGainBuff = "staticTargetGainCase" + testId
        outputBuff = "staticRefOutCase" + testId
    else:
        inputBuff = initialDelayBuff = targetDelayBuff = initialGainBuff = targetGainBuff = outputBuff = "NULL"

    if currPrm["C7100"] == "FALSE":
        idatFile.write("#if !defined(__C7100__)\n")
    if currPrm["demoCase"].lower() == "true":
        idatFile.write(
            "#if (defined(ALL_TEST_CASES) || (TEST_CASE == %d) || defined(DEMO_CASE))\n" % int(testId)
        )
    else:
        idatFile.write("#if (defined(ALL_TEST_CASES) || (TEST_CASE == %d))\n" % int(testId))

    idatFile.write("{\n")
    idatFile.write("%s, // Test pattern \n" % currPrm["testType"])
    idatFile.write("%s, // precision \n" % TISP_utils.resolve_AUDIOLIB_dType(dType))
    idatFile.write("%d, // mode \n" % currPrm["mode"])
    idatFile.write("%s, // Input buffer\n" % inputBuff)
    idatFile.write("%s, // initial delay buffer (NULL: node default 0) \n" % initialDelayBuff)
    idatFile.write("%s, // target delay buffer \n" % targetDelayBuff)
    idatFile.write("%s, // initial gain buffer (NULL: node default 1) \n" % initialGainBuff)
    idatFile.write("%s, // target gain buffer \n" % targetGainBuff)
    idatFile.write("%s, // Output buffer \n" % outputBuff)
    idatFile.write("%d, // Interleave \n" % currPrm["interleave"])
    idatFile.write("%d, // inChannels \n" % currPrm["inChannels"])
    idatFile.write("%d, // outChannels \n" % currPrm["outChannels"])
    idatFile.write("%d, // numSamples \n" % currPrm["numSamples"])
    idatFile.write("%d * sizeof(%s), // stride of input buffer \n" % (currPrm["strideIn"], dType))
    idatFile.write("%d * sizeof(%s), // stride of output buffer \n" % (currPrm["strideOut"], dType))
    idatFile.write("%d, // maxDelay \n" % currPrm["maxDelay"])
    idatFile.write("%d, // samplingRate \n" % int(currPrm["samplingRate"]))
    idatFile.write("%.6ff, // smoothingTimeDelay \n" % float(currPrm["smoothingTimeDelay"]))
    idatFile.write("%.6ff, // smoothingTimeGain \n" % float(currPrm["smoothingTimeGain"]))
    idatFile.write("%s, // Output data location \n" % currPrm["outputDataLocation"])
    idatFile.write("%d, // number of reps. \n" % int(currPrm["numReps"]))
    idatFile.write("%d, // numBlocks \n" % currPrm["numBlocks"])
    idatFile.write("%d, // test ID\n" % int(testId))
    idatFile.write("},\n")
    idatFile.write("#endif  // TEST_CASE guard\n")
    if currPrm["C7100"] == "FALSE":
        idatFile.write("#endif // if !defined(__C7100__)\n")
    idatFile.write("\n\n")


def gen_idat_file(idatFile, testCases):
    with open(os.path.join(script_dir, "../../common/ti_lice_header_idat.txt"), "r") as fIn:
        idatFile.writelines(fIn.readlines())
    idatFile.write('#include "%s_idat.h"\n' % KERNEL)
    idatFile.write("/*This file is autogenerated*/\n")
    idatFile.write("/*Please do not edit*/\n\n\n")
    for testCase in testCases:
        if testCase["testType"] == "STATIC":
            TISP_utils.gen_ifdefs(idatFile, testCase)

    idatFile.write("static %s_testParams_t testParams[] =  {\n" % KERNEL)
    for testCase in testCases:
        gen_testCaseParams(idatFile, testCase)
    idatFile.write("};\n\n")
    with open(os.path.join(script_dir, "test_param_function.txt"), "r") as fIn:
        idatFile.writelines(fIn.readlines())


def process_test_case(testCase):
    for key in ("mode", "interleave", "inChannels", "outChannels", "numSamples", "maxDelay", "numBlocks"):
        testCase[key] = int(testCase[key])
    testCase["strideIn"] = int(testCase["strideInElements"])
    testCase["strideOut"] = int(testCase["strideOutElements"])
    testCase["initialDelayArr"] = parse_paths(testCase, "initialDelay", True)
    testCase["delayArr"] = parse_paths(testCase, "delay", True)
    testCase["initialGainArr"] = parse_paths(testCase, "initialGain", False)
    testCase["gainArr"] = parse_paths(testCase, "gain", False)
    return testCase


def gen_test_case_header_file(testCase, rng):
    dType = testCase["dType"]
    inChannels = testCase["inChannels"]
    numSamples = testCase["numSamples"]
    numBlocks = testCase["numBlocks"]
    interleave = testCase["interleave"]
    outChannels = testCase["outChannels"]
    numPaths = inChannels * outChannels

    inputBuff = SmoothedDelayMixer.generate_inputs(rng, dType, interleave, inChannels, numSamples, numBlocks)

    initialDelay = testCase["initialDelayArr"]
    if initialDelay is None:
        initialDelay = np.full(numPaths, DEFAULT_DELAY, dtype=np.uint32)
    initialGain = testCase["initialGainArr"]
    if initialGain is None:
        initialGain = np.full(numPaths, DEFAULT_GAIN, dtype=np.float32)

    # The node is constructed with the initial values, then given the targets with setParams before the first frame
    kernel = SmoothedDelayMixer(
        in_channels=inChannels,
        out_channels=outChannels,
        num_samples=numSamples,
        in_dtype=dType,
        is_interleaved=interleave,
        mode=testCase["mode"],
        maxDelay=testCase["maxDelay"],
        pDelay=initialDelay,
        pGain=initialGain,
        smoothingTimeDelay=float(testCase["smoothingTimeDelay"]),
        smoothingTimeGain=float(testCase["smoothingTimeGain"]),
        samplingRate=int(testCase["samplingRate"]),
    )
    kernel.set_delay(testCase["delayArr"])
    kernel.set_gain(testCase["gainArr"])

    # Samples run along axis 0 when interleaved, axis 1 otherwise; one exec() per frame
    sampleAxis = 0 if interleave == 1 else 1
    blocks = np.split(inputBuff, numBlocks, axis=sampleAxis)
    outBlocks = [None] * numBlocks
    for n in range(numBlocks):
        outBlocks[n] = kernel.exec(blocks[n])
    outBuff = np.concatenate(outBlocks, axis=sampleAxis)

    file_io.write_header_file(
        inputBuff,
        testCase["initialDelayArr"],
        testCase["delayArr"],
        testCase["initialGainArr"],
        testCase["gainArr"],
        outBuff,
        testCase,
        "staticRefCase" + str(testCase["ID"]) + ".h",
    )
    return [np.min(outBuff), np.max(outBuff)]


myArgs = TISP_utils.getCmdLineArgs()

with open(os.path.join(script_dir, "test_cases_list.csv"), encoding="utf-8-sig") as csv_file:
    testCases = [process_test_case(tc) for tc in csv.DictReader(csv_file)]

rng = np.random.default_rng(1234)
for testCase in testCases:
    if testCase["testType"] == "STATIC":
        [minY, maxY] = gen_test_case_header_file(testCase, rng)
        print("Test case generation completed for test ID", testCase["ID"], "w/ min:", minY, "and max", maxY)

idatFileName = os.path.join(script_dir, "../../../AUDIOLIB/%s/%s_idat.c" % (KERNEL, KERNEL))
os.makedirs(os.path.dirname(idatFileName), exist_ok=True)
with open(idatFileName, "w") as idatFile:
    gen_idat_file(idatFile, testCases)

if platform == "linux" or platform == "linux2":
    call(["clang-format", "-style=file", "-i", idatFileName])

print("Idat file generation completed")
