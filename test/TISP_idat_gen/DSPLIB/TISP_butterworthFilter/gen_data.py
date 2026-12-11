# Copyright (C) 2026 Texas Instruments Incorporated
#
# SPDX-License-Identifier: LicenseRef-TI-TFL

from __future__ import print_function
from subprocess import call
from sys import platform

import csv
import os
import shutil
import sys

import numpy as np

sys.path.append("../../common")
import TISP_utils
sys.path.append(".")
from butterworthFilter import ButterworthFilter, ButterworthReference

KERNEL_NAME = "butterworthFilter"
OUTPUT_DIR = "../../../DSPLIB/TISP_butterworthFilter/test_data/"

# ButterworthFilterParamId values, and the key of each in the CSV update cells
PARAM_IDS = {"bypass": 0, "cutoff": 1, "type": 2, "all": 3}
NUM_UPDATES = 2


def c_float(value):
    """C float literal that always has a decimal point or exponent (1000 -> 1000.0f); NaN as NAN."""
    if np.isnan(float(value)):
        return "NAN"
    text = "{:.9g}".format(float(value))
    if not any(ch in text for ch in ".eE"):
        text += ".0"
    return text + "f"


def make_input(kind, rows, ch, fs, seed):
    """Test signals: noise exercises all frequencies, the others check specific behavior."""
    if kind == "impulse":  # impulse response, a different phase offset per channel
        x = np.zeros((rows, ch))
        for c in range(ch):
            x[min(c, rows - 1), c] = 1.0
    elif kind == "sine":  # one tone per channel from 50 Hz up to 0.4 fs
        t = np.arange(rows)[:, None] / fs
        f = np.linspace(50.0, 0.4 * fs, ch)[None, :]
        x = 0.9 * np.sin(2.0 * np.pi * f * t)
    elif kind == "step":
        x = np.ones((rows, ch))
    else:  # noise
        x = np.random.default_rng(seed).uniform(-1.0, 1.0, size=(rows, ch))
    return x.astype(np.float32)


def parse_update(block, text, testCase):
    """One CSV update: block (before which it is set, 0 = none) and cell "none", "cutoff=<Hz>", "type=<0..2>",
    "bypass=<0|1>" or "all=<cutoff>;<type>;<bypass>". Returns (block, paramId, cutoff, filterType, bypassMode) with the
    fields the update does not set left at the row's initial values."""
    cutoff, filterType, bypass = float(testCase["cutoff"]), int(testCase["filterType"]), 0
    text = text.strip()
    if (int(block) == 0) or (text.lower() == "none"):
        return (0, 0, cutoff, filterType, bypass)
    key, sep, value = text.partition("=")
    if (sep != "=") or (key not in PARAM_IDS):
        raise ValueError("test %s: update %r, expected <cutoff|type|bypass|all>=<value>" % (testCase["ID"], text))
    if key == "cutoff":
        cutoff = float(value)
    elif key == "type":
        filterType = int(value)
    elif key == "bypass":
        bypass = int(value)
    else:
        allValues = value.split(";")
        cutoff, filterType, bypass = float(allValues[0]), int(allValues[1]), int(allValues[2])
    return (int(block), PARAM_IDS[key], cutoff, filterType, bypass)


def model_set(model, update):
    """The node's setParams for one parsed update, on the model; returns whether it is accepted."""
    _, paramId, cutoff, filterType, bypass = update
    if paramId == PARAM_IDS["bypass"]:
        return model.set(bypassMode=bypass)
    if paramId == PARAM_IDS["cutoff"]:
        return model.set(cutoff=cutoff)
    if paramId == PARAM_IDS["type"]:
        return model.set(filterType=filterType)
    return model.set(cutoff=cutoff, filterType=filterType, bypassMode=bypass)


def updates_of(testCase):
    return [parse_update(testCase["update%dBlock" % (u + 1)], testCase["update%d" % (u + 1)], testCase)
            for u in range(NUM_UPDATES)]


def form_of(testCase):
    """biquadForm column: ALL (every form against the float64 reference) as 0, or 1 to 4."""
    text = testCase["biquadForm"].strip().upper()
    return 0 if text == "ALL" else int(text)


def gen_test_case_header_file(testCase):
    testId = testCase["ID"]
    order = int(testCase["order"])
    ftype = int(testCase["filterType"])
    cutoff = float(testCase["cutoff"])
    fs = float(testCase["sampleRate"])
    n = int(testCase["dataSize"])
    ch = int(testCase["numChannels"])
    reps = int(testCase["numExecReps"])
    form = form_of(testCase)
    expectError = int(testCase["expectError"])
    updates = updates_of(testCase)

    x = make_input(testCase["inputType"], reps * n, ch, fs, int(testId))

    # The forms filter a cutoff or type change differently (state meaning, ramp), so only bypass updates may run on
    # every form against the one float64 reference
    if (form == 0) and any((u[0] != 0) and (u[1] != PARAM_IDS["bypass"]) for u in updates):
        raise ValueError("test %s: a cutoff or type update needs one biquadForm, not ALL" % testId)

    # The verdict of the model must be the one the CSV states
    kwargs = dict(num_channels=ch, num_samples=n, order=order, sampleRate=fs, biquadForm=(form if form else 4),
                  smoothingTime=float(testCase["smoothingTime"]), cutoff=cutoff, filterType=ftype)
    forms = (1, 2, 3, 4) if form == 0 else (form,)
    try:
        models = [ButterworthReference(**dict(kwargs, biquadForm=f)) if form == 0 else ButterworthFilter(**kwargs)
                  for f in forms]
        rejected = False
    except ValueError:
        models, rejected = [], True
    if rejected != (expectError == 1):
        raise ValueError("test %s: the constructor %s the config, expectError is %d"
                         % (testId, "rejects" if rejected else "accepts", expectError))

    y = None
    if not rejected:
        # with ALL every form is checked against the same reference: the float64 one does not depend on the form
        model = models[0]
        blocks = []
        for blk in range(reps):
            for u, update in enumerate(updates):
                if update[0] == blk:
                    accepted = model_set(model, update)
                    if accepted != (expectError != (2 + u)):
                        raise ValueError("test %s: update %d is %s, expectError is %d"
                                         % (testId, u + 1, "accepted" if accepted else "rejected", expectError))
            blocks.append(model.exec(x[blk * n:(blk + 1) * n]))
        y = np.concatenate(blocks)

    # The test infrastructure copies packed static data (width = numChannels) into the pitched buffer
    # and compares the packed reference against the pitched output, so no padding is written here.
    if int(testCase["dataPitch"]) // 4 < ch:
        raise ValueError("test %s: dataPitch smaller than numChannels" % testId)

    os.makedirs(OUTPUT_DIR, exist_ok=True)
    with open(OUTPUT_DIR + "staticRefCase" + str(testId) + ".h", "w") as f:
        write_array(f, "staticRefInCase" + str(testId), x)
        if y is not None:
            write_array(f, "staticRefOutCase" + str(testId), y)

    print("Test case generation completed for test ID", testId, "order =", order, "type =", ftype)


def write_array(f, name, data):
    f.write("#ifdef WIN32\n")
    f.write("float %s[]=\n" % name)
    f.write("#else\n")
    f.write('__attribute__((section(".staticData"))) static float %s[]=\n' % name)
    f.write("#endif\n{\n")
    for row in data:
        f.write(", ".join("{:.9g}".format(float(v)) for v in row) + ",\n")
    f.write("};\n\n")


def gen_testCaseParams(idatFile, c):
    testId = c["ID"]
    updates = updates_of(c)
    if c["demoCase"] == "true":
        idatFile.write("#if (defined(ALL_TEST_CASES) || (TEST_CASE == %d) || defined(DEMO_CASE))\n" % int(testId))
    else:
        idatFile.write(
            "#if (defined(ALL_TEST_CASES) || (TEST_CASE == %d) || (TEST_CATEGORY == %d))\n"
            % (int(testId), int(c["testCategory"]))
        )
    idatFile.write("{\n")
    idatFile.write("STATIC, // Test pattern\n")
    idatFile.write("staticRefInCase%s, // Input\n" % testId)
    if int(c["expectError"]) == 1:
        idatFile.write("NULL, // Reference output: none, the constructor rejects the config\n")
    else:
        idatFile.write("staticRefOutCase%s, // Reference output\n" % testId)
    idatFile.write("%d, // Order\n" % int(c["order"]))
    idatFile.write("%d, // Filter type\n" % int(c["filterType"]))
    idatFile.write("%s, // Cutoff [Hz]\n" % c_float(c["cutoff"]))
    idatFile.write("%s, // Sample rate [Hz]\n" % c_float(c["sampleRate"]))
    idatFile.write("%d, // Biquad form, 0: every form\n" % form_of(c))
    idatFile.write("%s, // Smoothing time [ms]\n" % c_float(c["smoothingTime"]))
    idatFile.write("%s, // Tolerance against the reference\n" % c["tolerance"])
    idatFile.write("%d, // Data size\n" % int(c["dataSize"]))
    idatFile.write("%d, // Number of channels\n" % int(c["numChannels"]))
    idatFile.write("%d, // Data pitch [bytes]\n" % int(c["dataPitch"]))
    idatFile.write("%s, // Output data location\n" % c["outputDataLocation"])
    idatFile.write("%d, // Number of exec reps\n" % int(c["numExecReps"]))
    idatFile.write("{%s}, // Update blocks\n" % ", ".join("%d" % u[0] for u in updates))
    idatFile.write("{%s}, // Update param IDs\n" % ", ".join("%d" % u[1] for u in updates))
    idatFile.write("{%s}, // Update cutoffs [Hz]\n" % ", ".join(c_float(u[2]) for u in updates))
    idatFile.write("{%s}, // Update filter types\n" % ", ".join("%d" % u[3] for u in updates))
    idatFile.write("{%s}, // Update bypass modes\n" % ", ".join("%d" % u[4] for u in updates))
    idatFile.write("%d, // Expected error\n" % int(c["expectError"]))
    idatFile.write("%d, // Number of reps\n" % int(c["numReps"]))
    idatFile.write("%d, // Test ID\n" % int(testId))
    idatFile.write("},\n")
    idatFile.write("#endif\n\n")


def gen_idat_file(idatFile, testCases, testIdList):
    with open("../../common/ti_lice_header_idat.txt", "r") as fIn:
        idatFile.writelines(fIn.readlines())

    idatFile.write('#include "TISP_%s_idat.h"\n' % KERNEL_NAME)
    idatFile.write("/*This file is autogenerated*/\n")
    idatFile.write("/*Please do not edit*/\n\n")

    for c in testCases:
        if int(c["ID"]) in testIdList and c["testType"] == "STATIC":
            TISP_utils.gen_ifdefs(idatFile, c)

    idatFile.write("static TISP_%s_testParams_t testParams[] =\n{\n" % KERNEL_NAME)
    for c in testCases:
        if int(c["ID"]) in testIdList:
            gen_testCaseParams(idatFile, c)
    idatFile.write("};\n\n")

    with open("test_param_function.txt", "r") as fIn:
        idatFile.writelines(fIn.readlines())


# -----------------------------------------------------------------------
myArgs = TISP_utils.getCmdLineArgs()
testIdList = list(range(1, 999))

with open("test_cases_list.csv", encoding="utf-8-sig") as csv_file:
    testCases = list(csv.DictReader(csv_file))

for testCase in testCases:
    if myArgs.allCases or int(testCase["ID"]) in testIdList:
        if testCase["testType"] == "STATIC":
            gen_test_case_header_file(testCase)

idatFileName = "../../../DSPLIB/TISP_%s/TISP_%s_idat.c" % (KERNEL_NAME, KERNEL_NAME)
with open(idatFileName, "w") as idatFile:
    gen_idat_file(idatFile, testCases, testIdList)

if platform.startswith("linux") and shutil.which("clang-format"):
    call(["clang-format", "-style=file", "-i", idatFileName])
if platform.startswith("linux") and shutil.which("indent"):
    call(["indent", "-nut", "-i3", "-c55", "-l200", idatFileName])
    call(["rm", "-f", idatFileName + "~"])

print("Idat file generation completed")
