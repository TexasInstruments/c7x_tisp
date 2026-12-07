from __future__ import print_function
from subprocess import call
from sys import platform

import sys
import numpy as np
import csv

sys.path.append("../../common")
# from AUDIOLIB_idat_gen.common import TISP_utils
import TISP_utils
from dynamicRangeCompressor import DynamicRangeCompressor
import file_io
import os

# sys.path.append(os.path.abspath(os.path.join(os.path.dirname(__file__), '..', 'common')))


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
    samplingRate = currPrm["samplingRate"]
    levelDetector = currPrm["levelDetector"]
    rmsTime = currPrm["rmsTime"]
    lookaheadSamples = currPrm["lookaheadSamples"]
    thresholdDb = currPrm["thresholdDb"]
    ratio = currPrm["ratio"]
    kneeDb = currPrm["kneeDb"]
    attackTime = currPrm["attackTime"]
    releaseTime = currPrm["releaseTime"]
    makeupDb = currPrm["makeupDb"]
    linkMode = currPrm["linkMode"]
    nextThresholdDb = currPrm["nextThresholdDb"]
    nextRatio = currPrm["nextRatio"]
    nextLinkMode = currPrm["nextLinkMode"]
    changeFrame = currPrm["changeFrame"]
    bypassFrame = currPrm["bypassFrame"]
    unbypassFrame = currPrm["unbypassFrame"]
    inPlace = currPrm["inPlace"]
    strideIn0 = currPrm["strideInElements"]
    strideOut = currPrm["strideOutElements"]
    isInterleave = currPrm["isInterleave"]
    testType = currPrm["testType"]
    demoCase = currPrm["demoCase"]
    outputDataLocation = currPrm["outputDataLocation"]
    numReps = currPrm["numReps"]
    alignStride = currPrm["alignStride"]
    C7100 = currPrm["C7100"]
    numBlocks = currPrm["numBlocks"]

    if testType == "STATIC":
        in0 = "staticRefIn0Case" + testId
        out = "staticRefOutCase" + testId
    else:
        in0 = "NULL"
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

    testParamsFile.write("{\n")
    testParamsFile.write("%s, // Test pattern \n" % ((testType)))
    testParamsFile.write("%s, // Input buffer\n" % ((in0)))
    testParamsFile.write("%s, // Output buffer \n" % ((out)))
    testParamsFile.write("%s, // inSamples \n" % ((inSamples)))
    testParamsFile.write("%s, // inChannels \n" % ((inChannels)))
    testParamsFile.write("%s, // isInterleave \n" % ((isInterleave)))
    testParamsFile.write("%d, // samplingRate \n" % ((samplingRate)))
    testParamsFile.write("%d, // levelDetector \n" % ((levelDetector)))
    testParamsFile.write("%sf, // rmsTime \n" % ((rmsTime)))
    testParamsFile.write("%d, // lookaheadSamples \n" % ((lookaheadSamples)))
    testParamsFile.write("%sf, // thresholdDb \n" % ((thresholdDb)))
    testParamsFile.write("%sf, // ratio \n" % ((ratio)))
    testParamsFile.write("%sf, // kneeDb \n" % ((kneeDb)))
    testParamsFile.write("%sf, // attackTime \n" % ((attackTime)))
    testParamsFile.write("%sf, // releaseTime \n" % ((releaseTime)))
    testParamsFile.write("%sf, // makeupDb \n" % ((makeupDb)))
    testParamsFile.write("%d, // linkMode \n" % ((linkMode)))
    testParamsFile.write("%sf, // nextThresholdDb \n" % ((nextThresholdDb)))
    testParamsFile.write("%sf, // nextRatio \n" % ((nextRatio)))
    testParamsFile.write("%d, // nextLinkMode \n" % ((nextLinkMode)))
    testParamsFile.write("%d, // changeFrame \n" % ((changeFrame)))
    testParamsFile.write("%d, // bypassFrame \n" % ((bypassFrame)))
    testParamsFile.write("%d, // unbypassFrame \n" % ((unbypassFrame)))
    testParamsFile.write("%d, // inPlace \n" % ((inPlace)))
    if alignStride == "FALSE":
        testParamsFile.write("%s * sizeof(%s), // strideIn0 \n" % ((strideIn0, dType)))
        testParamsFile.write("%s * sizeof(%s), // strideOut \n" % ((strideOut, dType)))
    else:
        testParamsFile.write(
            "AUDIOLIB_CALC_STRIDE(%s * sizeof(%s), AUDIOLIB_ALIGN_SHIFT_64BYTES), // strideIn0 \n"
            % ((strideIn0), (dType))
        )
        testParamsFile.write(
            "AUDIOLIB_CALC_STRIDE(%s * sizeof(%s), AUDIOLIB_ALIGN_SHIFT_64BYTES), // strideOut \n"
            % ((strideOut), (dType))
        )

    testParamsFile.write("%s, // precision \n" % ((TISP_utils.resolve_AUDIOLIB_dType(dType))))
    testParamsFile.write("%s, // Output data location \n" % (outputDataLocation))
    testParamsFile.write("%d, // number of reps. \n" % (int(numReps)))
    testParamsFile.write("%d,// numBlocks \n" % ((numBlocks)))
    testParamsFile.write("%d, // test ID\n" % int(testId))
    testParamsFile.write("},\n")
    testParamsFile.write("#endif\n")

    if C7100 == "FALSE":
        testParamsFile.write("#endif // if !defined(__C7100__)\n")

    testParamsFile.write("\n\n")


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
    includeString = '#include "TISP_dynamicRangeCompressor_idat.h"'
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
    idatFile.write("static TISP_dynamicRangeCompressor_testParams_t testParams[] =  ")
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
    testCase["samplingRate"] = int(testCase["samplingRate"])
    testCase["levelDetector"] = int(testCase["levelDetector"])
    testCase["rmsTime"] = float(testCase["rmsTime"])
    testCase["lookaheadSamples"] = int(testCase["lookaheadSamples"])
    testCase["thresholdDb"] = float(testCase["thresholdDb"])
    testCase["ratio"] = float(testCase["ratio"])
    testCase["kneeDb"] = float(testCase["kneeDb"])
    testCase["attackTime"] = float(testCase["attackTime"])
    testCase["releaseTime"] = float(testCase["releaseTime"])
    testCase["makeupDb"] = float(testCase["makeupDb"])
    testCase["linkMode"] = int(testCase["linkMode"])
    testCase["nextThresholdDb"] = float(testCase["nextThresholdDb"])
    testCase["nextRatio"] = float(testCase["nextRatio"])
    testCase["nextLinkMode"] = int(testCase["nextLinkMode"])
    testCase["changeFrame"] = int(testCase["changeFrame"])
    testCase["bypassFrame"] = int(testCase["bypassFrame"])
    testCase["unbypassFrame"] = int(testCase["unbypassFrame"])
    testCase["inPlace"] = int(testCase["inPlace"])
    testCase["strideIn0"] = int(testCase["strideInElements"])
    testCase["strideOut"] = int(testCase["strideOutElements"])
    testCase["isInterleave"] = int(testCase["isInterleave"])
    testCase["numBlocks"] = int(testCase["numBlocks"])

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
    numBlocks = testCase["numBlocks"]
    isInterleave = testCase["isInterleave"]

    np.random.seed(int(testId))
    npType = "float32"

    # The compressor starts with the gain at 0 dB, the ramp at the make-up gain and the levels and the delay line at 0,
    # and all of it carries across the blocks; before block n (0-based) n == changeFrame - 1 sets thresholdDb, ratio and
    # linkMode to their next* values, n == bypassFrame - 1 engages bypass (clears the state) and n == unbypassFrame - 1
    # releases it
    prm = dict(thresholdDb=testCase["thresholdDb"], ratio=testCase["ratio"], kneeDb=testCase["kneeDb"],
               attackTime=testCase["attackTime"], releaseTime=testCase["releaseTime"], makeupDb=testCase["makeupDb"],
               linkMode=testCase["linkMode"], bypassMode=0)
    model = DynamicRangeCompressor(num_samples=inSamples, num_channels=inChannels, in_dtype=npType,
                                   is_interleaved=isInterleave,
                                   samplingRate=testCase["samplingRate"], levelDetector=testCase["levelDetector"],
                                   rmsTime=testCase["rmsTime"], lookaheadSamples=testCase["lookaheadSamples"], **prm)
    in0 = model.generate_inputs(num_blocks=numBlocks, signal=testCase["signal"], thresholdDb=testCase["thresholdDb"])
    # [numBlocks, inSamples, inChannels] when interleaved, [numBlocks, inChannels, inSamples] otherwise
    if isInterleave:
        in0 = in0.transpose(0, 2, 1)
    out = np.empty_like(in0)
    minGainDb = 0.0
    for n in range(numBlocks):
        if n == testCase["changeFrame"] - 1:
            prm["thresholdDb"] = testCase["nextThresholdDb"]
            prm["ratio"] = testCase["nextRatio"]
            prm["linkMode"] = testCase["nextLinkMode"]
        if n == testCase["bypassFrame"] - 1:
            prm["bypassMode"] = 1
        if n == testCase["unbypassFrame"] - 1:
            prm["bypassMode"] = 0
        model.set(**prm)
        out[n] = model.exec(in0[n])
        minGainDb = min(minGainDb, float(np.min(model.gainDb)))
    # the fullscale cases must drive the gain below -38 dB, where the linear gain is below 2^-6.3
    if testCase["signal"] == "fullscale":
        assert minGainDb < -38.0, "case %s: gain only reached %.1f dB" % (testId, minGainDb)
        print("case", testId, "lowest gain %.1f dB" % minGainDb)

    in0 = in0.reshape(numBlocks * in0.shape[1], in0.shape[2])
    out = out.reshape(numBlocks * out.shape[1], out.shape[2])

    headerFileName = "staticRefCase" + str(testId) + ".h"
    file_io.write_header_file(in0, out, testCase, headerFileName)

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


idatFileName = "../../../AUDIOLIB/TISP_dynamicRangeCompressor/TISP_dynamicRangeCompressor_idat.c"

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
