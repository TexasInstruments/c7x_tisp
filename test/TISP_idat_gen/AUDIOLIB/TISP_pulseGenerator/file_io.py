from __future__ import print_function
from subprocess import call
from sys import platform

import os
import matplotlib.pyplot as plt


# ===============================================================
# Helper: Platform-specific attribute writer
# ===============================================================
def write_attributes(f, attributes, stringToWrite):
    """Helper function to write platform-specific C attributes."""
    f.write("#ifdef WIN32\n")
    f.write(stringToWrite)
    f.write("#else\n")
    f.write(attributes + stringToWrite)
    f.write("#endif\n")
    f.write("{\n")


# ===============================================================
# Plot Signal (frame-aware)
# ===============================================================
def plot_Signals(out, totalSamples, testId):
    """Plots the generated pulse signal and saves it to a file.

    Args:
        out (numpy.ndarray): The array of output samples.
        totalSamples (int): The total number of samples in 'out' (numSamples * numBlocks).
        testId (str): The test case ID for naming.
    """
    base_output_dir = "../../../AUDIOLIB/TISP_pulseGenerator/test_data/plot_diagrams"
    output_dir = os.path.join(base_output_dir, f"Testcase_{testId}")
    os.makedirs(output_dir, exist_ok=True)

    filename = f"Testcase_{testId}.png"

    plt.figure(figsize=(10, 4))
    plt.step(range(totalSamples), out, where="post", label="Pulse Output", color="blue")
    plt.title(f"pulseGenerator (Test Case {testId}) - {totalSamples} samples")
    plt.xlabel("Sample Index")
    plt.ylabel("Amplitude")
    plt.grid(True)
    plt.legend()
    plt.tight_layout()

    plt.savefig(os.path.join(output_dir, filename), bbox_inches="tight")
    plt.close()


# ===============================================================
# Write C Header File (frame-aware, consistent format)
# ===============================================================
def write_header_file(out, testCase, headerFileName):
    """Writes the generated signal data to a C header file.

    Args:
        out (numpy.ndarray): The array of output samples (totalSamples long).
        testCase (dict): The dictionary of test case parameters.
        headerFileName (str): The name for the output .h file.
    """
    testId = testCase["ID"]
    numSamples = testCase["numSamples"]  # Samples *per frame*
    numBlocks = testCase["numBlocks"]  # Number of frames
    totalSamples = numSamples * numBlocks  # Total samples in the 'out' array

    dType = testCase["dType"]

    attributesOut = '__attribute__((section(".staticData"))) static '

    outputDir = "../../../AUDIOLIB/TISP_pulseGenerator/test_data/"

    if not os.path.exists(outputDir):
        os.mkdir(outputDir)

    with open(outputDir + headerFileName, "w") as f:
        write_attributes(
            f,
            attributesOut,
            dType + " " + "staticRefOutCase" + str(testId) + f"[{totalSamples}]=\n",
        )

        f.write(f"    /* Frame-based output: {numBlocks} frames of {numSamples} samples */\n")

        # Loop frame by frame to write data with comments
        for frame in range(numBlocks):
            f.write(f"    /* Frame {frame} */\n")
            start_idx = frame * numSamples
            end_idx = (frame + 1) * numSamples

            frame_samples = ", ".join(f"{x:}" for x in out[start_idx:end_idx])
            f.write("    " + frame_samples + ",\n")

        f.write("};\n\n")

    # Optional Linux formatting
    if platform == "linux" or platform == "linux2":
        try:
            call(
                [
                    "indent",
                    "-nut",
                    "-i3",
                    "-l100",
                    os.path.join(outputDir, headerFileName),
                ]
            )
            call(
                ["rm", os.path.join(outputDir, headerFileName + "~")]
            )  # remove backup file
        except OSError as e:
            print(
                f"Warning: Formatting command (indent/rm) failed. Is it installed? Error: {e}"
            )
