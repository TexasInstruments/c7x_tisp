from __future__ import print_function
from subprocess import call
from sys import platform

import sys
import numpy as np
import csv

sys.path.append("../../common")
import TISP_utils
from gainNChSmoothing import GainNChSmoothing

# CSV C type names -> numpy dtype names used by the reference model
NP_DTYPE = {"float": "float32", "double": "float64"}
import file_io

# Map fadeType string to integer
fadeType_map = {"SYMMETRIC": 0, "SMOOTH": 1}


def gen_gains(gainSpec, numChannels):
    """Per-channel gains from a CSV gain column, in the case's gainUnit

    Args:
        param1 (str): "RAND" for gains in [0, 2], "RANDNEG" for gains in [-2, 2] (SMOOTH only),
                      "RANDDB" for dB gains in [-60, 6], or one number used for every channel
        param2 (int): Number of channels

    Returns:
        np.ndarray: float32 gains, one per channel
    """
    if gainSpec == "RAND":
        return np.random.uniform(low=0.0, high=2.0, size=(numChannels)).astype("float32")
    if gainSpec == "RANDNEG":
        return np.random.uniform(low=-2.0, high=2.0, size=(numChannels)).astype("float32")
    if gainSpec == "RANDDB":
        return np.random.uniform(low=-60.0, high=6.0, size=(numChannels)).astype("float32")
    return np.full(numChannels, float(gainSpec), dtype="float32")


def gen_testCaseParams(testParamsFile, currPrm):
    """Generate and write test case parameters to idat file

    Args:
        param1 (file object): Input file object to idat.c file
        param2 (dict object): Dict object with test case parameter

    """

    testId = currPrm["ID"]
    dType = currPrm["dType"]
    inChannels = currPrm["inChannels"]
    inSamples = currPrm["inSamples"]
    isInterleave = currPrm["isInterleave"]
    bypassMode = currPrm["bypassMode"]
    samplingRate = currPrm["samplingRate"]
    fadeTime = currPrm["fadeTime"]
    fadeType = currPrm["fadeType"]
    updateBlock = currPrm["updateBlock"]
    updateFadeTime = currPrm["updateFadeTime"]
    updateFadeType = currPrm["updateFadeType"]
    strideIn0 = currPrm["strideInElements"]
    strideOut = currPrm["strideOutElements"]
    testType = currPrm["testType"]
    demoCase = currPrm["demoCase"]
    outputDataLocation = currPrm["outputDataLocation"]
    numReps = currPrm["numReps"]
    alignStride = currPrm["alignStride"]
    C7100 = currPrm["C7100"]
    numBlocks = currPrm["numBlocks"]

    if testType == "STATIC":
        in0 = "staticRefIn0Case" + testId
        in1 = "staticRefIn1Case" + testId
        out = "staticRefOutCase" + testId
    else:
        in0 = "NULL"
        in1 = "NULL"
        out = "NULL"

    if C7100 == "FALSE":
        testParamsFile.write("#if !defined(__C7100__)\n")

    if demoCase == "true":
        testParamsFile.write(
            "#if (defined(ALL_TEST_CASES) || (TEST_CASE == %d) || defined(DEMO_CASE))\n"
            % (int(testId))
        )
    else:
        testParamsFile.write(
            "#if (defined(ALL_TEST_CASES) || (TEST_CASE == %d))\n" % (int(testId))
        )

    idatFile.write("{\n")
    idatFile.write("%s, // Test pattern \n" % ((testType)))
    idatFile.write("%s, // Input buffer\n" % ((in0)))
    idatFile.write("%s, // Gains: initial, target, mid-stream update \n" % ((in1)))
    idatFile.write("%s, // Output buffer \n" % ((out)))
    idatFile.write("%s, // inSamples \n" % ((inSamples)))
    idatFile.write("%s, // inChannels \n" % ((inChannels)))
    idatFile.write("%s, // isInterleave \n" % ((isInterleave)))
    idatFile.write("%s, // bypassMode \n" % ((bypassMode)))
    idatFile.write("%sf, // samplingRate \n" % ((samplingRate)))
    idatFile.write("%sf, // fadeTime \n" % ((fadeTime)))
    idatFile.write("%d, // fadeType (0=SYMMETRIC, 1=SMOOTH) \n" % (fadeType_map[fadeType]))
    idatFile.write("%d, // updateBlock (0=no mid-stream update) \n" % ((updateBlock)))
    idatFile.write("%sf, // updateFadeTime \n" % ((updateFadeTime)))
    idatFile.write("%d, // updateFadeType (0=SYMMETRIC, 1=SMOOTH) \n" % (fadeType_map[updateFadeType]))
    idatFile.write("%d, // gainUnit (0=linear, 1=dB) \n" % (currPrm["gainUnit"]))
    if alignStride == "FALSE":
        idatFile.write("%s * sizeof(%s), // strideIn0 \n" % ((strideIn0, dType)))
        idatFile.write("%s * sizeof(%s), // strideOut \n" % ((strideOut, dType)))
    else:
        idatFile.write(
            "AUDIOLIB_CALC_STRIDE(%s * sizeof(%s), AUDIOLIB_ALIGN_SHIFT_64BYTES), // strideIn0 \n"
            % ((strideIn0), (dType))
        )
        idatFile.write(
            "AUDIOLIB_CALC_STRIDE(%s * sizeof(%s), AUDIOLIB_ALIGN_SHIFT_64BYTES), // strideOut \n"
            % ((strideOut), (dType))
        )

    idatFile.write("%s, // precision \n" % ((TISP_utils.resolve_AUDIOLIB_dType(dType))))
    idatFile.write("%s, // Output data location \n" % (outputDataLocation))
    idatFile.write("%d, // number of reps. \n" % (int(numReps)))
    idatFile.write("%d,// numBlocks \n" % ((numBlocks)))
    idatFile.write("%d, // test ID\n" % int(testId))
    idatFile.write("},\n")
    idatFile.write("#endif\n")

    if C7100 == "FALSE":
        testParamsFile.write("#endif // if !defined(__C7100__)\n")

    idatFile.write("\n\n")


def gen_idat_file(idatFile, testCases):
    """Generate the idat file

    Args:
        param1 (file object): Input file object to idat.c file
        param2 (dict object): Dict object with test case parameter

    """

    fIn = open("../../common/ti_lice_header_idat.txt", "r")
    lines = fIn.readlines()
    fIn.close()
    idatFile.writelines(lines)
    includeString = '#include "TISP_gainNChSmoothing_idat.h"'
    idatFile.writelines(includeString)
    idatFile.write("\n")
    idatFile.write("/*This file is autogenerated*/\n")
    idatFile.write("/*Please do not edit*/\n")
    idatFile.write("\n\n")
    # generate ifdefs for header files
    for testCase in testCases:
        if testCase["testType"] == "STATIC":
            TISP_utils.gen_ifdefs(idatFile, testCase)

    # generate parameters for test cases
    idatFile.write("static TISP_gainNChSmoothing_testParams_t testParams[] =  ")
    idatFile.write("{\n")

    for testCase in testCases:
        gen_testCaseParams(idatFile, testCase)

    idatFile.write("};\n\n")
    fIn = open("test_param_function.txt", "r")
    lines = fIn.readlines()

    idatFile.writelines(lines)


def process_test_case(testCase):
    """Convert str to int for necessary parameters

    Args:
        Param1(:obj: dict) : Dictionary object with test case parameters

    Returns:
        Obj: Dictionary object with necessary parameters converted to int

    """

    testCase["testId"] = int(testCase["ID"])
    testCase["inChannels"] = int(testCase["inChannels"])
    testCase["inSamples"] = int(testCase["inSamples"])
    testCase["isInterleave"] = int(testCase["isInterleave"])
    testCase["bypassMode"] = int(testCase["bypassMode"])
    testCase["samplingRate"] = float(testCase["samplingRate"])
    testCase["fadeTime"] = float(testCase["fadeTime"])
    testCase["fadeType"] = testCase["fadeType"].upper()
    testCase["initGain"] = testCase["initGain"].upper()
    testCase["targetGain"] = testCase["targetGain"].upper()
    testCase["updateBlock"] = int(testCase["updateBlock"])
    testCase["updateGain"] = testCase["updateGain"].upper()
    testCase["updateFadeTime"] = float(testCase["updateFadeTime"])
    testCase["updateFadeType"] = testCase["updateFadeType"].upper()
    testCase["strideIn0"] = int(testCase["strideInElements"])
    testCase["strideOut"] = int(testCase["strideOutElements"])
    testCase["numBlocks"] = int(testCase["numBlocks"])
    testCase["gainUnit"] = int(testCase["gainUnit"])

    return testCase


def gen_test_case_header_file(testCase):
    """Generate test case and write out input, filter, and output tensor
    into a header file usable in C/C++ code.

    Args:
        param1 (:obj: dict): A dict object with all the test case
        parameters

    Returns:
        [int int]: Minimum and maximum value in output feature tensor

    """

    ##############################
    # Get test parameter of case #
    ##############################

    testId = testCase["ID"]
    dType = testCase["dType"]
    inChannels = testCase["inChannels"]
    inSamples = testCase["inSamples"]
    isInterleave = testCase["isInterleave"]
    bypassMode = testCase["bypassMode"]
    numBlocks = testCase["numBlocks"]
    updateBlock = testCase["updateBlock"]

    [minVal, maxVal] = [-10, 10]

    if dType[0] == "f":
        in0 = np.random.uniform(
            low=minVal, high=maxVal, size=(inChannels * numBlocks, inSamples)
        ).astype("float32")

    initGains = gen_gains(testCase["initGain"], inChannels)
    targetGains = gen_gains(testCase["targetGain"], inChannels)
    updateGains = gen_gains(testCase["updateGain"], inChannels)

    # [numBlocks, inSamples, inChannels] when interleaved, [numBlocks, inChannels, inSamples] otherwise
    blocks = in0.reshape(numBlocks, inChannels, inSamples)
    if isInterleave:
        blocks = blocks.transpose(0, 2, 1)

    # The node fades to the initial gains; the target gains set after construction retarget
    # that fade, and the update at updateBlock (if any) retargets it, possibly with a new fade time and type.
    # bypass copies the input to the output, leaving the gain unapplied
    model = GainNChSmoothing(num_samples=inSamples, num_channels=inChannels, in_dtype=NP_DTYPE[dType],
                             is_interleaved=isInterleave, samplingRate=testCase["samplingRate"],
                             fadeTime=testCase["fadeTime"], fadeType=testCase["fadeType"],
                             pGains=initGains, bypassMode=bypassMode, gainUnit=testCase["gainUnit"])
    model.set(initialGain=None, gain=targetGains)
    outBlocks = np.empty_like(blocks)
    for n in range(numBlocks):
        if (updateBlock > 0) and (n == updateBlock):
            model.set(initialGain=None, gain=updateGains, fadeTime=testCase["updateFadeTime"],
                      fadeType=testCase["updateFadeType"])
        outBlocks[n] = model.exec(blocks[n])

    in0 = blocks.reshape(numBlocks * blocks.shape[1], blocks.shape[2])
    out = outBlocks.reshape(numBlocks * blocks.shape[1], blocks.shape[2]).astype("float32")
    in1 = np.concatenate((initGains, targetGains, updateGains))

    headerFileName = "staticRefCase" + str(testId) + ".h"
    file_io.write_header_file(in0, in1, out, testCase, headerFileName)

    return [np.min(out), np.max(out)]


# CSV file with paratmeters for all test cases
testCasesCsvFile = "test_cases_list.csv"
testIdList = []  # list of test IDs that we want to generate test data
testIdList += range(0, 60)

myArgs = TISP_utils.getCmdLineArgs()


def gen_test_case(testCase):
    if testCase["testType"] == "STATIC":
        [minY, maxY] = gen_test_case_header_file(testCase)
        print(
            "Test case generation completed for test ID",
            testCase["ID"],
            "w/ min:",
            minY,
            "and max",
            maxY,
        )
    else:
        print(
            "Skipping test case generation for test ID",
            testCase["ID"],
            "as tesType is RANDOM",
        )


#############################################################################
# Open CSV file with test cases and generate header file with test data for #
# test cases of interest; based on testIdList                               #
#############################################################################

with open(testCasesCsvFile, encoding="utf-8-sig") as csv_file:
    testCaseReader = csv.DictReader(csv_file)
    testCases = list(testCaseReader)

    for testCase in testCases:
        testCase = process_test_case(testCase)

    for testCase in testCases:
        if myArgs.allCases == True:
            gen_test_case(testCase)
        elif int(testCase["ID"]) in testIdList:
            gen_test_case(testCase)


idatFileName = "../../../AUDIOLIB/TISP_gainNChSmoothing/TISP_gainNChSmoothing_idat.c"

##########################################################################
# Generate idat.cpp file by parsing all the test cases in the CSV file # #
##########################################################################


with open(idatFileName, "w") as idatFile:
    gen_idat_file(idatFile, testCases)


if platform == "linux" or platform == "linux2":
    call(["clang-format", "-style=file", "-i", idatFileName])
    call(["indent", "-nut", "-i3", "-c55", "-l200", idatFileName])
    call(["rm", idatFileName + "~"])  # remove backup file


print("Idat file generation completed")
