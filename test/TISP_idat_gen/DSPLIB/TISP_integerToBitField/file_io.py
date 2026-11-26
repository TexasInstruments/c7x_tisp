import os


def write_attributes(f, attributes, stringToWrite):
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


def fmt(v):
    """C literal of an integer element (64-bit limits need special care)"""
    v = int(v)
    if v == -(1 << 63):
        return "(-9223372036854775807LL-1)"
    if v > (1 << 63) - 1:
        return "%dULL" % v
    return "%d" % v


def write_matrix(f, data):
    rows, cols = data.shape
    for y in range(0, rows):
        for x in range(0, cols):
            print("{:>2}".format(fmt(data[y, x])), file=f, end=", ")
        print(" ", file=f)
    f.write("\n};")
    f.write("\n\n")


def write_header_file(inData, outData, outType, testCase, headerFileName):
    """Write the static input and reference output of a test case.

    inData / outData are the 2D matrices exactly as the node sees them (rows of the buffers).
    """
    testId = testCase["ID"]
    dType = testCase["dType"]

    attributes = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../DSPLIB/TISP_integerToBitField/test_data/"

    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    with open(outputDir + headerFileName, "w") as f:
        write_attributes(f, attributes, dType + " " + "staticRefInCase" + str(testId) + "[]=\n")
        write_matrix(f, inData)

        write_attributes(f, attributes, outType + " " + "staticRefOutCase" + str(testId) + "[]=\n")
        write_matrix(f, outData)
