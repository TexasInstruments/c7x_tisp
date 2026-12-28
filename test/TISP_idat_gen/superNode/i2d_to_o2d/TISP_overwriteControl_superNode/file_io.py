from __future__ import print_function

import importlib.util
import os

# the array writer of the node test
_spec = importlib.util.spec_from_file_location("ow_node_io", "../../../AUDIOLIB/TISP_overwriteControl/file_io.py")
_nodeIo = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_nodeIo)


def write_header_file(in0, flags, values, out, testCase, headerFileName):
    """in0 and out: [rows, cols] in the layout of the buffers; flags: int32 [numChannels]; values: float32 [numChannels]"""
    testId = testCase["ID"]
    dType = testCase["dType"]
    isInt = dType[0] == "i"
    attributes = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../../superNode/i2d_to_o2d/TISP_overwriteControl_superNode/test_data/"
    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    cols = in0.shape[1]
    with open(outputDir + headerFileName, "w") as f:
        _nodeIo.write_array(f, attributes, dType + " staticRefInCase" + str(testId) + "[]=\n", in0, isInt, cols)
        _nodeIo.write_array(f, attributes, "int32_t staticRefFlagsCase" + str(testId) + "[]=\n", flags, True, 16)
        _nodeIo.write_array(f, attributes, "float staticRefValuesCase" + str(testId) + "[]=\n", values, False, 8)
        _nodeIo.write_array(f, attributes, dType + " staticRefOutCase" + str(testId) + "[]=\n", out, isInt, cols)
