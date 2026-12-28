# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

from subprocess import call
from sys import platform

import sys
import csv
import numpy as np

sys.path.append("../../common")
import TISP_utils
import file_io

from cascadeBiquadHighPrecision import CascadeBiquadHighPrecision
from coeff_gen import SAMPLE_RATE, gen_coeff_set

KERNEL_NAME = "TISP_cascadeBiquadHighPrecision"
RNG_SEED = 20261119


def process_test_case(testCase):
    """Convert str to int/float/bool for the numeric parameters."""
    for key in [
        "dataSize",
        "numChannels",
        "numStages",
        "dataPitch",
        "filterVarPitch",
        "retuneBlock",
        "numExecReps",
        "numReps",
        "testCategory",
    ]:
        testCase[key] = int(testCase[key])
    testCase["smoothingTimeMs"] = float(testCase["smoothingTimeMs"])
    testCase["enableNChCoeffs"] = testCase["enableNChCoeffs"] == "True"
    return testCase


def run_reference(testCase, inputData, rawA, rawB):
    """Run the bit-exact node model with the call sequence of the node.

    The node smooths when its smoothing time is more than 0. Its default coefficients are the first set of
    the kernel, which is applied at once; a retune ramps.
    """
    dataSize = testCase["dataSize"]
    # shared coefficients are one [numStages, 5] set, per channel coefficients [numChannels, numStages, 5]
    shape = (testCase["numStages"], 5)
    if testCase["enableNChCoeffs"]:
        shape = (testCase["numChannels"],) + shape
    model = CascadeBiquadHighPrecision(
        num_channels=testCase["numChannels"],
        num_samples=dataSize,
        numStages=testCase["numStages"],
        pRawCoeffs=rawA.reshape(shape),
        smoothingTimeMs=testCase["smoothingTimeMs"],
        sampleRate=SAMPLE_RATE,
    )

    outputData = np.zeros_like(inputData)
    outputData64 = np.zeros(inputData.shape, dtype=np.float64)
    for execRep in range(testCase["numExecReps"]):
        if (rawB is not None) and (execRep == testCase["retuneBlock"]):
            model.set(pRawCoeffs=rawB)
        rows = slice(execRep * dataSize, (execRep + 1) * dataSize)
        outputData[rows] = model.exec(inputData[rows])
        outputData64[rows] = model.kernel.exec64(inputData[rows])

    return outputData, model.kernel, outputData64


def snr_db(ref, test):
    noise = np.sum((ref - test) ** 2)
    return np.inf if noise == 0.0 else 10.0 * np.log10(np.sum(ref**2) / noise)


def gen_test_case_header_file(testCase, rng):
    testId = testCase["ID"]
    numSets = testCase["numChannels"] if testCase["enableNChCoeffs"] else 1
    numStages = testCase["numStages"]

    rawA = gen_coeff_set(testCase["coeffSetA"], numSets, numStages, rng)
    rawB = gen_coeff_set(testCase["coeffSetB"], numSets, numStages, rng)

    inputData = rng.uniform(
        low=-1.0,
        high=1.0,
        size=(testCase["numExecReps"] * testCase["dataSize"], testCase["numChannels"]),
    ).astype(np.float32)

    outputData, model, outputData64 = run_reference(testCase, inputData, rawA, rawB)
    print("   ID %s float32 model vs float64 reference: %.1f dB" % (testId, snr_db(outputData64, outputData)))

    # final state rows: 2 * stage + {0: Sa, 1: Sb}
    stateOut = model.state.reshape(2 * numStages, testCase["numChannels"])

    # the node takes and returns the direct-form coefficients one set at a time, [numSets][numStages][5]
    arrays = [
        ("staticRefIn", inputData),
        ("staticRefRawCoeffA", None if rawA is None else rawA.reshape(numSets, -1)),
        ("staticRefRawCoeffB", None if rawB is None else rawB.reshape(numSets, -1)),
        ("staticRefOut", outputData),
        ("staticRefOutFp64", outputData64, "double"),
        ("staticRefFilterVarOut", stateOut),
    ]
    file_io.write_header_file(arrays, testCase, "staticRefCase" + str(testId) + ".h")

    return [np.min(outputData), np.max(outputData)]


def gen_testCaseParams(idatFile, testCase):
    testId = testCase["ID"]

    def static_name(prefix, present=True):
        if (testCase["testType"] == "STATIC") and present:
            return prefix + "Case" + testId
        return "NULL"

    idatFile.write("#if (defined(ALL_TEST_CASES) || (TEST_CASE == %d))\n" % int(testId))

    idatFile.write("{\n")
    idatFile.write("%s, // Test pattern \n" % testCase["testType"])
    idatFile.write("%s, // Input vector \n" % static_name("staticRefIn"))
    idatFile.write(
        "%s, // Initial direct-form coefficients \n"
        % static_name("staticRefRawCoeffA", testCase["coeffSetA"] != "none")
    )
    idatFile.write(
        "%s, // Retune direct-form coefficients \n"
        % static_name("staticRefRawCoeffB", testCase["coeffSetB"] != "none")
    )
    idatFile.write("%s, // Output vector \n" % static_name("staticRefOut"))
    idatFile.write("%s, // Double precision output vector \n" % static_name("staticRefOutFp64"))
    idatFile.write("%s, // Final filter state \n" % static_name("staticRefFilterVarOut"))
    idatFile.write("%s, // dataType \n" % TISP_utils.resolve_DSPLIB_dType(testCase["dataType"]))
    idatFile.write("%d, // dataSize \n" % testCase["dataSize"])
    idatFile.write("%d, // numChannels \n" % testCase["numChannels"])
    idatFile.write("%d, // numStages \n" % testCase["numStages"])
    idatFile.write("%d, // dataPitch \n" % testCase["dataPitch"])
    idatFile.write("%d, // filterVarPitch \n" % testCase["filterVarPitch"])
    idatFile.write("%d, // enableNChCoeffs \n" % (1 if testCase["enableNChCoeffs"] else 0))
    idatFile.write("%sf, // smoothingTimeMs \n" % repr(testCase["smoothingTimeMs"]))
    idatFile.write("%sf, // sampleRate \n" % repr(SAMPLE_RATE))
    idatFile.write("%d, // retuneBlock \n" % testCase["retuneBlock"])
    idatFile.write("%d, // Number of execution repetitions \n" % testCase["numExecReps"])
    idatFile.write("%d, // Number of repetitions \n" % testCase["numReps"])
    idatFile.write("%d, // test ID\n" % int(testId))
    idatFile.write("},\n")
    idatFile.write("#endif\n\n")


def gen_idat_file(idatFile, testCases):
    with open("../../common/ti_lice_header_idat.txt", "r") as fIn:
        idatFile.writelines(fIn.readlines())
    idatFile.write('#include "%s_idat.h"\n' % KERNEL_NAME)
    idatFile.write("/*This file is autogenerated*/\n")
    idatFile.write("/*Please do not edit*/\n\n\n")

    for testCase in testCases:
        if testCase["testType"] == "STATIC":
            TISP_utils.gen_ifdefs(idatFile, testCase)

    idatFile.write("static %s_testParams_t testParams[] = {\n" % KERNEL_NAME)
    for testCase in testCases:
        gen_testCaseParams(idatFile, testCase)
    idatFile.write("};\n\n")

    with open("test_param_function.txt", "r") as fIn:
        idatFile.writelines(fIn.readlines())


myArgs = TISP_utils.getCmdLineArgs()

with open("test_cases_list.csv", encoding="utf-8-sig") as csvFile:
    testCases = [process_test_case(testCase) for testCase in csv.DictReader(csvFile)]

for testCase in testCases:
    # per case seed keeps the data of a case stable when other cases change
    rng = np.random.default_rng(RNG_SEED + int(testCase["ID"]))
    if testCase["testType"] == "STATIC":
        [minY, maxY] = gen_test_case_header_file(testCase, rng)
        print(
            "Test case generation completed for test ID",
            testCase["ID"],
            "w/ min:",
            minY,
            "and max",
            maxY,
        )

idatFileName = "../../../DSPLIB/%s/%s_idat.c" % (KERNEL_NAME, KERNEL_NAME)

with open(idatFileName, "w") as idatFile:
    gen_idat_file(idatFile, testCases)

if platform == "linux" or platform == "linux2":
    call(["clang-format", "-style=file", "-i", idatFileName])
    call(["indent", "-nut", "-i3", "-c55", "-l200", idatFileName])
    call(["rm", "-f", idatFileName + "~"])

print("Idat file generation completed")
