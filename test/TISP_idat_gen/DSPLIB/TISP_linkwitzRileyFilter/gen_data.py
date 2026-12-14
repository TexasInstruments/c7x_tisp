from __future__ import print_function
from subprocess import call
from sys import platform

import sys
import numpy as np
import csv

sys.path.append("../../common")
import TISP_utils
from linkwitzRileyFilter import LinkwitzRileyFilter, LinkwitzRileyReference
import file_io

# CSV C type names -> numpy dtype names used by the reference model
NP_DTYPE = {"float": "float32", "double": "float64"}

def c_float(value):
    """C float literal that always has a decimal point or exponent (1000 -> 1000.0f); NaN as NAN."""
    if np.isnan(float(value)):
        return "NAN"
    text = "{:.9g}".format(float(value))
    if not any(ch in text for ch in ".eE"):
        text += ".0"
    return text + "f"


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
    testParamsFile.write("%s, // bypassMode \n" % ((bypassMode)))
    testParamsFile.write("%s, // samplingRate \n" % (c_float(currPrm["samplingRate"])))
    testParamsFile.write("%d, // order \n" % (currPrm["order"]))
    testParamsFile.write("%d, // biquadForm (0=every form, 1=DF1, 2=DF2, 3=TDF2, 4=high precision) \n" % (currPrm["biquadForm"]))
    testParamsFile.write("%s, // smoothingTime \n" % (c_float(currPrm["smoothingTime"])))
    testParamsFile.write("%s, // cutoff \n" % (c_float(currPrm["cutoff"])))
    testParamsFile.write("%d, // filterType (0=low-pass, 1=high-pass, 2=all-pass) \n" % (currPrm["filterType"]))
    testParamsFile.write("%d, // updateBlock (0=no update) \n" % (currPrm["updateBlock"]))
    testParamsFile.write("%s, // updateCutoff \n" % (c_float(currPrm["updateCutoff"])))
    testParamsFile.write("%d, // updateFilterType \n" % (currPrm["updateFilterType"]))
    testParamsFile.write("%d, // updateBypassMode \n" % (currPrm["updateBypassMode"]))
    testParamsFile.write("%d, // expectError \n" % (currPrm["expectError"]))
    if alignStride == "FALSE":
        testParamsFile.write("%s * sizeof(%s), // strideIn0 \n" % ((strideIn0, dType)))
        testParamsFile.write("%s * sizeof(%s), // strideOut \n" % ((strideOut, dType)))
    else:
        testParamsFile.write(
            "DSPLIB_CALC_STRIDE(%s * sizeof(%s), DSPLIB_ALIGN_SHIFT_64BYTES), // strideIn0 \n"
            % ((strideIn0), (dType))
        )
        testParamsFile.write(
            "DSPLIB_CALC_STRIDE(%s * sizeof(%s), DSPLIB_ALIGN_SHIFT_64BYTES), // strideOut \n"
            % ((strideOut), (dType))
        )

    testParamsFile.write("%s, // precision \n" % ((TISP_utils.resolve_DSPLIB_dType(dType))))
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
    includeString = '#include "TISP_linkwitzRileyFilter_idat.h"'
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
    idatFile.write("static TISP_linkwitzRileyFilter_testParams_t testParams[] =  ")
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
    testCase["order"] = int(testCase["order"])
    # ALL: every form against the float64 reference, as 0
    testCase["biquadForm"] = 0 if testCase["biquadForm"].strip().upper() == "ALL" else int(testCase["biquadForm"])
    testCase["smoothingTime"] = float(testCase["smoothingTime"])
    testCase["cutoff"] = float(testCase["cutoff"])
    testCase["filterType"] = int(testCase["filterType"])
    testCase["strideIn0"] = int(testCase["strideInElements"])
    testCase["strideOut"] = int(testCase["strideOutElements"])
    testCase["numBlocks"] = int(testCase["numBlocks"])
    testCase["expectError"] = int(testCase["expectError"])
    testCase["updateBlock"] = int(testCase["updateBlock"])
    testCase["updateCutoff"] = float(testCase["updateCutoff"])
    testCase["updateFilterType"] = int(testCase["updateFilterType"])
    testCase["updateBypassMode"] = int(testCase["updateBypassMode"])

    return testCase


def gen_test_case_header_file(testCase):
    """Generate test case and write out input and output tensor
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
    biquadForm = testCase["biquadForm"]
    expectError = testCase["expectError"]
    updateBlock = testCase["updateBlock"]

    in0 = np.random.default_rng(int(testId)).uniform(-1.0, 1.0, size=(inSamples * numBlocks, inChannels))
    in0 = in0.astype("float32")

    # ALL compares every form with one reference, so it allows only bypass updates
    isFilterUpdate = (testCase["updateCutoff"] != testCase["cutoff"]) or (
        testCase["updateFilterType"] != testCase["filterType"])
    if (biquadForm == 0) and (updateBlock != 0) and isFilterUpdate:
        raise ValueError("test %s: a cutoff or type update needs one biquadForm, not ALL" % testId)
    # The node checks the pitch, the model does not
    if testCase["strideIn0"] < inChannels or testCase["strideOut"] < inChannels:
        raise ValueError("test %s: strideInElements and strideOutElements must be at least inChannels" % testId)

    kwargs = dict(num_channels=inChannels, num_samples=inSamples, in_dtype=NP_DTYPE[dType], order=testCase["order"],
                  sampleRate=testCase["samplingRate"], biquadForm=(biquadForm if biquadForm else 4),
                  smoothingTime=testCase["smoothingTime"], cutoff=testCase["cutoff"],
                  filterType=testCase["filterType"], bypassMode=testCase["bypassMode"])
    try:
        # ALL: every form against the float64 reference
        model = LinkwitzRileyReference(**kwargs) if biquadForm == 0 else LinkwitzRileyFilter(**kwargs)
    except ValueError as err:
        raise ValueError("test %s: the constructor rejects the config: %s" % (testId, err))

    blocks = in0.reshape(numBlocks, inSamples, inChannels)
    outBlocks = np.empty_like(blocks)
    for n in range(numBlocks):
        if (updateBlock != 0) and (n == updateBlock):
            # kAll, as the test sets it
            accepted = model.set(cutoff=testCase["updateCutoff"], filterType=testCase["updateFilterType"],
                                 bypassMode=testCase["updateBypassMode"])
            if accepted != (expectError != 2):
                raise ValueError("test %s: the update is %s, expectError is %d"
                                 % (testId, "accepted" if accepted else "rejected", expectError))
        outBlocks[n] = model.exec(blocks[n])
    out = outBlocks.reshape(numBlocks * inSamples, inChannels).astype("float32")

    headerFileName = "staticRefCase" + str(testId) + ".h"
    file_io.write_header_file(in0, out, testCase, headerFileName)

    return [np.min(out), np.max(out)]


# CSV file with parameters for all test cases
testCasesCsvFile = "test_cases_list.csv"
testIdList = []  # list of test IDs that we want to generate test data
testIdList += range(0, 200)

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


idatFileName = "../../../DSPLIB/TISP_linkwitzRileyFilter/TISP_linkwitzRileyFilter_idat.c"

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
