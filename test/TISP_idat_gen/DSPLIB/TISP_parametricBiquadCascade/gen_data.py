"""Test data generator for TISP_parametricBiquadCascade.

Each CSV row is one GUI scenario: the knobs the node is built with (filterType, freq, gain, Q), the knobs the user
turns (paramUpdate), and when (updateBlock). The C test does
    constructor(knobs) -> setParams(kBypass, bypassMode) -> exec() x numBlocks,
with a setParams at updateBlock and, if update2Block > 0, a setParams(kAll) back to the knobs at update2Block.

Knob columns (units: freq in Hz, gain in dB):
    filterType, freq, gain, Q
        RANDOM, one value for every stage, one value per stage separated by ';' (the same for every channel), or
        numSets x numStages values, [set][stage], with '|' allowed between the sets (e.g. "12;10|5;13")
paramUpdate:
    none (no knob is turned, updateBlock = 0), all=RANDOM (every knob), or one or more <knob>=<value> separated by
    spaces, knob = type, freq, gain or q, value as in the knob columns (e.g. "gain=0;-6;-4", "type=12 gain=9 q=2"),
    and bypass=<0|1> to switch bypass (e.g. "bypass=1", "bypass=1 gain=3")
The setParams id follows from the knobs turned, as a GUI would send it: one knob -> kFilterType, kFreq, kGain or kQ;
bypass alone -> kBypass; more than one (bypass included) -> kAll. update2Block sets the initial knobs and bypassMode.
biquadForm: DSPLIB_BIQUAD_DF1, DSPLIB_BIQUAD_DF2, DSPLIB_BIQUAD_TDF2 or 4 (high precision, the node's default), written to
    the idat as it is, as in the TISP_cascadeBiquad test; other values (0 = DSPLIB_BIQUAD_TIF, 5) test the constructor.
stateRowsPerStage: state buffer rows per stage given to the node; 0 = the rows of biquadForm (4 for DF1, else 2).
testType: STATIC = white noise in [-1, 1), SINE = sineAmplitude x sin(2 pi sineFrequency t) on every channel; both
are stored as static arrays. RANDOM knobs and the noise are seeded with the test ID.
"""

from __future__ import print_function
from subprocess import call
from sys import platform

import sys
import numpy as np
import csv

sys.path.append("../../common")
import TISP_utils
from parametricBiquadCascade import ParametricBiquadCascade, BIQUAD_FORMS, BIQUAD_DF1
import file_io

# Map the update parameter to ParametricBiquadCascadeParamId
updateParamId_names = {0: "kBypass", 1: "kFilterType", 2: "kFreq", 3: "kGain", 4: "kQ", 5: "kAll"}
# setParams id of a move of one knob
knobParamId = {"FilterType": 1, "Freq": 2, "Gain": 3, "Q": 4, "Bypass": 0}


def gen_testCaseParams(testParamsFile, currPrm):
    """Generate and write test case parameters to idat file

    Args:
        param1 (file object): Input file object to idat.c file
        param2 (dict object): Dict object with test case parameter

    """

    testId = currPrm["ID"]
    dType = currPrm["dType"]
    testType = currPrm["testType"]
    demoCase = currPrm["demoCase"]
    C7100 = currPrm["C7100"]

    if testType in ("STATIC", "SINE"):
        inp = "staticRefInCase" + testId
        types = "staticRefTypeCase" + testId
        knobs = "staticRefKnobsCase" + testId
        out = "staticRefOutCase" + testId
    else:
        inp = "NULL"
        types = "NULL"
        knobs = "NULL"
        out = "NULL"

    if C7100 == "FALSE":
        testParamsFile.write("#if !defined(__C7100__)\n")

    if demoCase == "TRUE":
        testParamsFile.write(
            "#if (defined(ALL_TEST_CASES) || (TEST_CASE == %d) || defined(DEMO_CASE))\n"
            % (int(testId))
        )
    else:
        testParamsFile.write(
            "#if (defined(ALL_TEST_CASES) || (TEST_CASE == %d))\n" % (int(testId))
        )

    idatFile.write("{\n")
    idatFile.write("STATIC, // Test pattern (%s input, stored as a static array) \n" % ((testType)))
    idatFile.write("%s, // Input buffer\n" % ((inp)))
    idatFile.write("%s, // Filter types: initial design, then update design \n" % ((types)))
    idatFile.write("%s, // freq, gain, Q of the initial design, then of the update design \n" % ((knobs)))
    idatFile.write("%s, // Output buffer \n" % ((out)))
    idatFile.write("%d, // dataSize \n" % ((currPrm["dataSize"])))
    idatFile.write("%d, // numChannels \n" % ((currPrm["numChannels"])))
    idatFile.write("%d, // numStages \n" % ((currPrm["numStages"])))
    idatFile.write("%s, // biquadForm \n" % ((currPrm["biquadForm"])))
    idatFile.write("%d, // stateRowsPerStage (0=rows of biquadForm) \n" % ((currPrm["stateRowsPerStage"])))
    idatFile.write("%d, // enableNChCoeffs \n" % ((currPrm["enableNChCoeffs"])))
    idatFile.write("%d * sizeof(%s), // strideIn \n" % ((currPrm["strideInElements"], dType)))
    idatFile.write("%d * sizeof(%s), // strideOut \n" % ((currPrm["strideOutElements"], dType)))
    idatFile.write("%d, // bypassMode \n" % ((currPrm["bypassMode"])))
    idatFile.write("%sf, // sampleRate \n" % ((currPrm["sampleRate"])))
    idatFile.write("%sf, // smoothingTime \n" % ((currPrm["smoothingTime"])))
    idatFile.write("%d, // updateBlock (0=no update) \n" % ((currPrm["updateBlock"])))
    idatFile.write("%d, // updateParamId (%s, from the moved target columns) \n" % ((currPrm["updateParamId"],
                                                      updateParamId_names[currPrm["updateParamId"]]
                                                      if currPrm["updateBlock"] > 0 else "none")))
    idatFile.write("%d, // updateBypassMode: bypassMode after the update \n" % ((currPrm["updateBypassMode"])))
    idatFile.write("%d, // update2Block (0=none): kAll back to the initial design \n" % ((currPrm["update2Block"])))
    idatFile.write("%d, // expectError (1=constructor, 2=update) \n" % ((currPrm["expectError"])))
    idatFile.write("%s, // precision \n" % ((TISP_utils.resolve_DSPLIB_dType(dType))))
    idatFile.write("%s, // Output data location \n" % (currPrm["outputDataLocation"]))
    idatFile.write("%d, // number of reps. \n" % (int(currPrm["numReps"])))
    idatFile.write("%d, // numBlocks \n" % ((currPrm["numBlocks"])))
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
    includeString = '#include "TISP_parametricBiquadCascade_idat.h"'
    idatFile.writelines(includeString)
    idatFile.write("\n")
    idatFile.write("/*This file is autogenerated*/\n")
    idatFile.write("/*Please do not edit*/\n")
    idatFile.write("\n\n")
    # generate ifdefs for header files
    for testCase in testCases:
        if testCase["testType"] in ("STATIC", "SINE"):
            TISP_utils.gen_ifdefs(idatFile, testCase)

    # generate parameters for test cases
    idatFile.write("static TISP_parametricBiquadCascade_testParams_t testParams[] =  ")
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
    for key in ("numChannels", "dataSize", "strideInElements", "strideOutElements", "numStages", "stateRowsPerStage",
                "enableNChCoeffs", "numBlocks", "bypassMode", "updateBlock", "update2Block", "expectError"):
        testCase[key] = int(testCase[key])
    for key in ("sampleRate", "smoothingTime", "sineAmplitude", "sineFrequency"):
        testCase[key] = float(testCase[key])
    testCase["demoCase"] = testCase["demoCase"].upper()

    # The setParams id of the move: the knob moved, or kAll when several are
    testCase["updateCells"] = ParametricBiquadCascade.param_update_cells(testCase["paramUpdate"])
    moved = [name for name in ParametricBiquadCascade.KNOB_NAMES if name in testCase["updateCells"]]
    testCase["updateBypassMode"] = testCase["updateCells"].get("Bypass", testCase["bypassMode"])
    if "Bypass" in testCase["updateCells"]:
        moved.append("Bypass")
    if testCase["updateBlock"] == 0:
        if moved:
            raise ValueError("test %s: knobs %s turned but updateBlock is 0" % (testCase["ID"], moved))
        testCase["updateParamId"] = 0
    elif not moved:
        raise ValueError("test %s: updateBlock %d but paramUpdate is none" % (testCase["ID"], testCase["updateBlock"]))
    else:
        testCase["updateParamId"] = knobParamId[moved[0]] if len(moved) == 1 else 5

    return testCase


def gen_test_case_header_file(testCase):
    """Generate test case and write out input, design and output
    into a header file usable in C/C++ code.

    Args:
        param1 (:obj: dict): A dict object with all the test case
        parameters

    Returns:
        [float float]: Minimum and maximum value of the output

    """

    ##############################
    # Get test parameter of case #
    ##############################

    testId = testCase["ID"]
    numChannels = testCase["numChannels"]
    dataSize = testCase["dataSize"]
    numStages = testCase["numStages"]
    numBlocks = testCase["numBlocks"]
    sampleRate = testCase["sampleRate"]
    updateBlock = testCase["updateBlock"]
    updateParamId = testCase["updateParamId"]
    update2Block = testCase["update2Block"]
    numSets = numChannels if testCase["enableNChCoeffs"] else 1

    # Same draws for the same case on every run
    np.random.seed(int(testId))

    if testCase["testType"] == "SINE":
        inp = ParametricBiquadCascade.generate_sine_inputs(numBlocks * dataSize, numChannels, testCase["sineAmplitude"],
                                                           testCase["sineFrequency"], sampleRate)
    else:
        inp = ParametricBiquadCascade.generate_inputs(numBlocks, dataSize, numChannels)
    design = ParametricBiquadCascade.knobs_from_row(testCase, numSets, numStages, sampleRate)
    update, _ = ParametricBiquadCascade.knobs_after_update(testCase["updateCells"], design, numSets, numStages,
                                                           sampleRate)

    out = np.zeros_like(inp)
    expectError = 0
    # biquadForm: the DSPLIB name or the node's value; other numbers reach the constructor as they are
    biquadForm = BIQUAD_FORMS.get(testCase["biquadForm"], None)
    biquadForm = int(testCase["biquadForm"]) if biquadForm is None else biquadForm
    formStateRows = 4 if biquadForm == BIQUAD_DF1 else 2
    try:
        if testCase["stateRowsPerStage"] not in (0, formStateRows):
            raise ValueError("the state buffer does not have the rows of biquadForm")
        model = ParametricBiquadCascade(num_channels=numChannels, num_samples=dataSize, in_dtype="float32",
                                        numStages=numStages, biquadForm=biquadForm,
                                        enableNChCoeffs=testCase["enableNChCoeffs"],
                                        sampleRate=sampleRate, smoothingTime=testCase["smoothingTime"],
                                        pFilterType=design[0], pFreq=design[1], pGain=design[2], pQ=design[3],
                                        bypassMode=testCase["bypassMode"])
    except ValueError:
        expectError = 1

    if expectError == 0:
        for n in range(numBlocks):
            if (updateBlock > 0) and (n == updateBlock):
                fields = {"pFilterType": update[0], "pFreq": update[1], "pGain": update[2], "pQ": update[3],
                          "bypassMode": testCase["updateBypassMode"]}
                if updateParamId == 0:
                    fields = {"bypassMode": fields["bypassMode"]}
                elif updateParamId != 5:
                    keep = ["pFilterType", "pFreq", "pGain", "pQ"][updateParamId - 1]
                    fields = {keep: fields[keep]}
                if not model.set(**fields):
                    expectError = 2
            if (update2Block > 0) and (n == update2Block):
                assert model.set(pFilterType=design[0], pFreq=design[1], pGain=design[2], pQ=design[3],
                                 bypassMode=testCase["bypassMode"])
            out[n * dataSize:(n + 1) * dataSize] = model.exec(inp[n * dataSize:(n + 1) * dataSize])

    if expectError != testCase["expectError"]:
        raise ValueError("test %s: the model gives expectError %d, the CSV says %d"
                         % (testId, expectError, testCase["expectError"]))

    types = np.concatenate((design[0].ravel(), update[0].ravel())).astype("int32")
    knobs = np.concatenate([d.ravel() for d in design[1:]] + [u.ravel() for u in update[1:]]).astype("float32")

    headerFileName = "staticRefCase" + str(testId) + ".h"
    file_io.write_header_file(inp, types, knobs, out, testCase, headerFileName)

    return [np.min(out), np.max(out)]


# CSV file with paratmeters for all test cases
testCasesCsvFile = "test_cases_list.csv"
testIdList = []  # list of test IDs that we want to generate test data
testIdList += range(0, 200)

myArgs = TISP_utils.getCmdLineArgs()


def gen_test_case(testCase):
    if testCase["testType"] in ("STATIC", "SINE"):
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


idatFileName = "../../../DSPLIB/TISP_parametricBiquadCascade/TISP_parametricBiquadCascade_idat.c"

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
