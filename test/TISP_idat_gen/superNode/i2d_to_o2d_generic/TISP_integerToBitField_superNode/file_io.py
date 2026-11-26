import os


def fmt(v):
    """C literal of an integer element (64-bit limits need special care)"""
    v = int(v)
    if v == -(1 << 63):
        return "(-9223372036854775807LL-1)"
    if v > (1 << 63) - 1:
        return "%dULL" % v
    return "%d" % v


def write_attributes(f, attributes, stringToWrite):
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


def write_matrix(f, data):
    rows, cols = data.shape
    for y in range(0, rows):
        for x in range(0, cols):
            print("{:>2}".format(fmt(data[y, x])), file=f, end=", ")
        print(" ", file=f)
    f.write("\n};")
    f.write("\n\n")


def write_header_file(inData, outData, outType, testCase, headerFileName):
    """Write the static input frame and reference output frame of a test case (2D matrices, packed rows)."""
    testId = testCase["ID"]
    dType = testCase["dType"]

    attributes = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../../superNode/i2d_to_o2d_generic/TISP_integerToBitField_superNode/test_data/"

    if not os.path.exists(outputDir):
        os.makedirs(outputDir)

    with open(outputDir + headerFileName, "w") as f:
        write_attributes(f, attributes, dType + " " + "staticRefInCase" + str(testId) + "[]=\n")
        write_matrix(f, inData)

        write_attributes(f, attributes, outType + " " + "staticRefOutCase" + str(testId) + "[]=\n")
        write_matrix(f, outData)
