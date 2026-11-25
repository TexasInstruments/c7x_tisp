"""
TISP_downwardExpander class implementation
"""

import os
import numpy as np
import sys

script_dir = os.path.dirname(os.path.abspath(__file__))
sys.path.append(os.path.join(script_dir, "../../"))
# Import from common module
from common import Kernel
from common import AUDIOLIB_utils

sys.path.append(script_dir)
import designed_cases

# Import AUDIOLIB_idat_gen as audiolib
# If MCU_PLUS_SDK_ROOT is set, use it; otherwise fall back to relative path (OOB SDK layout)
mcu_sdk_root = os.environ.get("MCU_PLUS_SDK_ROOT")
if mcu_sdk_root:
    sys.path.append(os.path.join(mcu_sdk_root, "source", "audiolib", "test"))
else:
    sys.path.append(os.path.join(script_dir, "../../../../../audiolib/test"))

import AUDIOLIB_idat_gen as audiolib


def downward_expander_process_f32(x, threshold_dB, ratio, kneeWidth_dB, attackCoeff, releaseCoeff, holdSamples,
                                  gainState, holdState):
    """One interleaved block [numSamples, numChannels] through the expander, in float32 like the kernel.

    The kernel evaluates every stage (abs floor, dB20, knee parameters, target gain, smoothing, undB20, multiply)
    in single precision, so each operation here is rounded to float32; the transcendentals are computed in float64
    and rounded once, which mimics a correctly rounded log10f / powf. gainState / holdState carry the envelope and
    the hold counter from the previous block (None: rest). Returns (y, gainState, holdState).
    """
    f32 = np.float32
    x = np.asarray(x, dtype=f32)
    numSamples, numChannels = x.shape
    thr, rat, knee, att, rel, hold = (
        np.asarray(a, dtype=f32).reshape(-1)
        for a in (threshold_dB, ratio, kneeWidth_dB, attackCoeff, releaseCoeff, holdSamples)
    )
    zero, one, half = f32(0), f32(1), f32(0.5)

    # abs floored at DBL_EPSILON (as MATLAB), then dB20
    xAbs = np.maximum(np.abs(x), f32(2.220446049250313e-16))
    xDb = np.log10(xAbs.astype(np.float64)).astype(f32) * f32(20)

    # Knee parameters (kernel: kneeParams_exec); a hard knee runs as a zero-width soft knee
    hardKnee = knee <= zero
    width = np.where(hardKnee, zero, knee).astype(f32)
    ratioMinusOne = (rat - one).astype(f32)
    kneeLower = (thr - width * half).astype(f32)
    kneeUpper = (thr + width * half).astype(f32)
    with np.errstate(divide="ignore", invalid="ignore"):
        invDoubleWidth = (one / (width + width)).astype(f32)
    softKneeCoeff = np.where(hardKnee, zero, (one - rat) * invDoubleWidth).astype(f32)

    # Target gain (kernel: targetGain_vec)
    halfWidth = ((kneeUpper - kneeLower) * half).astype(f32)
    fromUpper = (xDb - kneeUpper).astype(f32)
    belowKnee = fromUpper < (kneeLower - kneeUpper)
    kneeDist = np.minimum(fromUpper, zero)
    slope = np.where(belowKnee, ratioMinusOne, (kneeDist * softKneeCoeff).astype(f32))
    dist = np.where(belowKnee, (fromUpper + halfWidth).astype(f32), kneeDist)
    target = (slope * dist).astype(f32)

    # Gain smoothing with hold (kernel: smoothStep_vec), sequential in time, vectorised over channels
    g = np.zeros(numChannels, f32) if gainState is None else np.asarray(gainState, dtype=f32).copy()
    h = np.zeros(numChannels, f32) if holdState is None else np.asarray(holdState, dtype=f32).copy()
    omAtt = (one - att).astype(f32)
    omRel = (one - rel).astype(f32)
    relFloor = np.where(zero < rel, -np.finfo(f32).tiny, zero).astype(f32)
    gain = np.empty_like(xDb)
    for n in range(numSamples):
        t = target[n]
        attackMode = t <= g
        below = t < g
        holdNext = (h + one).astype(f32)
        elapsed = hold < holdNext
        h = np.where(below, holdNext, np.where(attackMode, h, zero)).astype(f32)
        attCoeffHold = np.where(elapsed, att, one)
        attDrive = np.where(elapsed, (omAtt * t).astype(f32), zero)
        relDrive = ((omRel * t).astype(f32) + relFloor).astype(f32)
        sgRelease = ((rel * g).astype(f32) + relDrive).astype(f32)
        sgAttack = ((attCoeffHold * g).astype(f32) + attDrive).astype(f32)
        g = np.where(attackMode, sgAttack, sgRelease).astype(f32)
        gain[n] = g

    # dB -> linear (undB20: 10^(g/20), flushing results below FLT_MIN to 0) and apply
    with np.errstate(over="ignore"):
        lin = np.power(10.0, gain.astype(np.float64) / 20.0)
    lin = np.where(lin > np.finfo(f32).max, np.finfo(f32).max, lin)
    lin = np.where(lin < np.finfo(f32).tiny, 0.0, lin).astype(f32)
    return (x * lin).astype(f32), g, h


class DownwardExpander:
    """Reference model of the TISP DownwardExpander node (pyeval), float32, interleaved [num_samples, num_channels].

    The gain envelope and the hold counter are kept in self.gainState / self.holdState from one exec() to the next,
    like the node's two state buffers. Constructor argument names are the node's TunableParams field names.
    """

    def __init__(
        self,
        *,
        num_samples,
        num_channels,
        in_dtype,
        pThresholdDb,
        pRatio,
        pKneeWidthDb,
        pAttackCoeff,
        pReleaseCoeff,
        pHoldSamples,
        bypassMode=0,
        **_,
    ):
        self.num_samples = int(num_samples)
        self.num_channels = int(num_channels)
        self.dtype = np.dtype(in_dtype)
        if self.dtype != np.float32:
            raise ValueError(f"DownwardExpander supports float32 only, got {self.dtype}")
        self.params = tuple(
            np.asarray(p, dtype=np.float32).reshape(-1)
            for p in (pThresholdDb, pRatio, pKneeWidthDb, pAttackCoeff, pReleaseCoeff, pHoldSamples)
        )
        self.bypass = bool(bypassMode)
        self.init()

    def init(self):
        """Reset the carried gain envelope (dB) and hold counter to rest."""
        self.gainState = None
        self.holdState = None

    def reset(self):
        self.init()

    def exec(self, x):
        """Expand one interleaved frame [num_samples, num_channels]; the state stays in self."""
        if self.bypass:
            # bypass copies the input and leaves the envelope and hold counter untouched
            return x
        y, self.gainState, self.holdState = downward_expander_process_f32(
            x, *self.params, self.gainState, self.holdState
        )
        return y.astype(self.dtype)


class TISP_downwardExpander(Kernel):
    def __init__(self, *, libRootDir, blockSize=None, numChannels=None, **_):

        libName = "tisp"
        kernelName = "downwardExpander"

        super().__init__(libName, libRootDir, kernelName)

        # Store blockSize and numChannels as instance variables
        self._blockSize = blockSize
        self._numChannels = numChannels

        # Initialize the dB20 and undB20 converters with blockSize and numChannels
        self._db20_converter = audiolib.AUDIOLIB_dB20(
            dType="float", inChannels=numChannels, inSamples=blockSize
        )
        self._undb20_converter = audiolib.AUDIOLIB_undB20(
            dType="float", inChannels=numChannels, inSamples=blockSize
        )
        self.init()

    def init(self):
        """Reset the carried gain envelope and hold counter to rest.

        exec() takes no state input here; it returns (y, gainStateOut, holdStateOut)
        and a stateful caller keeps those in self.gainState / self.holdState.
        """
        self.gainState = None
        self.holdState = None

    """ Kernel Core Algorithm """

    def exec(
        self,
        x,
        threshold_dB,
        ratio,
        kneeWidth_dB,
        attackCoeff,
        releaseCoeff,
        holdSamples,
    ):
        """
        Audio dynamic range expander function

        Implements the feed-forward, log-domain expander of the MATLAB `expander` System
        object (https://www.mathworks.com/help/audio/ref/expander-system-object.html), which
        follows Giannoulis/Massberg/Reiss, "Digital Dynamic Range Compressor Design - A
        Tutorial and Analysis" (JAES 60(6), 2012):

            abs -> dB -> gain computer -> level detector (with hold) -> linear -> multiply

        Static characteristic (T = threshold, R = ratio, W = knee width):
            x < T - W/2             : x_sc = T + (x - T) * R
            T - W/2 <= x <= T + W/2 : x_sc = x + (1 - R) * (x - T - W/2)^2 / (2W)
            x > T + W/2             : x_sc = x

        Gain smoothing is the branching peak detector (paper Eq. 16) with MATLAB's hold
        time: while the computed gain falls (attack) a counter runs, and the smoothed gain
        is held until it exceeds holdSamples. A release sample restarts the counter, a sample
        with target == gain leaves it unchanged - see the header of TISP_downwardExpander.hpp
        for the exact rule (measured on the MATLAB expander). There is no make-up gain.

        Parameters:
        - x: input signal in linear domain (interleaved format)
        - threshold_dB: threshold in dB below which expansion is applied (array of size numChannels)
        - ratio: expansion ratio >= 1 (array of size numChannels)
        - kneeWidth_dB: kneewidth in dB specifying the transition region (array of size numChannels)
        - attackCoeff: attack coefficient in range [0, 1) (array of size numChannels)
        - releaseCoeff: release coefficient in range [0, 1) (array of size numChannels)
        - holdSamples: hold time in samples before attack smoothing starts (array of size numChannels)

        Returns:
        - y: expanded audio signal in linear domain (interleaved format)
        - gainStateOut: per-channel envelope after the last sample. This is the quantity
          the node's pGainState buffer holds once the signal has been processed, so it is
          directly comparable against the kernel's state.
        - holdStateOut: per-channel hold counter after the last sample, the quantity the
          node's pHoldState buffer holds.

        """

        # Shared with the DownwardExpander reference model: one float32 implementation of the whole
        # chain, mirroring the kernel stage by stage. This model sees the whole signal, so the
        # envelope and hold counter always start from rest.
        return downward_expander_process_f32(
            x,
            threshold_dB,
            ratio,
            kneeWidth_dB,
            attackCoeff,
            releaseCoeff,
            holdSamples,
            None,
            None,
        )

    def write_wav_output(self, testId, wavName, fs, xFile, params, bypass=False):
        """
        Run the WHOLE input file of a WAV test case through the model and write the result.

        Only the first blockSize samples go into the C header; this output is the full-length
        signal for listening and analysis. Its first blockSize samples equal the header's
        reference apart from the header input's 6-decimal rounding, since the model is causal
        and starts from rest either way. Written as 32-bit float to
        wav/out/case<testId>_<name>_out.wav.

        Args:
            xFile: whole input file, (numChannels, samples)
            params: (threshold_dB, ratio, kneeWidth_dB, attackCoeff, releaseCoeff, holdSamples)
        """
        from scipy.io import wavfile

        numChannels, numSamples = xFile.shape

        if bypass:
            y = xFile.T
        else:
            # exec() sizes itself and the dB converters from these; restore them for the header path
            blockSize = self._blockSize
            self._blockSize = numSamples
            self._db20_converter._inSamples = numSamples
            self._undb20_converter._inSamples = numSamples
            try:
                y, _, _ = self.exec(xFile.T, *params)
            finally:
                self._blockSize = blockSize
                self._db20_converter._inSamples = blockSize
                self._undb20_converter._inSamples = blockSize

        outDir = os.path.join(designed_cases.WAV_DIR, "out")
        os.makedirs(outDir, exist_ok=True)
        stem = os.path.splitext(os.path.basename(wavName))[0]
        outPath = os.path.join(outDir, f"case{testId}_{stem}_out.wav")
        wavfile.write(outPath, fs, np.squeeze(y).astype(np.float32))
        print(f"  case {testId}: {wavName} ({numSamples} samples x {numChannels} ch) -> {outPath}")

    """ Test Case Processing Functions """

    def process_test_case(
        self, testCasesCsv, licenseFileName, output_dir=None, gen_idat_header=False
    ):
        """
        Process test cases and write the results to header files.

        Args:
            test_cases: List of dictionaries containing test case parameters
            output_dir: Directory to write the output files
            licenseFileName: Path to license file

        Returns:
            None
        """

        # if output directory not given, proceed to use default location for test data
        if output_dir == None:
            output_dir = self.libRootDir + "/test/" + self.kernelDirName

        outputStaticData = f"{output_dir}/test_data"

        # Create output directory if it doesn't exist
        os.makedirs(output_dir, exist_ok=True)

        # read test cases from given location into a dataframe
        testCasesDf = self.read_test_cases(testCasesCsv)

        # number of entries
        numTestCases = len(testCasesDf)

        # extract the column names only for test parameters struct definition
        # The optional parameter columns are floats / per-channel lists, not uint32 test
        # parameters, so they stay out of the C struct (see designed_cases.PARAM_COLUMNS).
        testParams = [c for c in testCasesDf.columns.to_list() if c not in designed_cases.PARAM_COLUMNS]

        # TODO: add header struct entries for buffers (order matters)
        bufferParams = [
            "staticIn",
            "staticOut",
            "staticGainOut",
            "staticHoldOut",
            "threshold_dB",
            "ratio",
            "kneeWidth_dB",
            "attackCoeff",
            "releaseCoeff",
            "holdSamples",
        ]

        testParamHeaderKeys = testParams + bufferParams

        # TODO: define the data types for each test parameter entry in csv (in order)
        testParamsDataType = ["uint32_t"] * len(testParams)
        testParamsBufferType = ["void*"] * len(bufferParams)

        testParamHeaderValues = testParamsDataType + testParamsBufferType

        # Define test parameter metadata structure
        testParamsHeaderStruct = dict(zip(testParamHeaderKeys, testParamHeaderValues))

        libHeader = "audiolib"

        if gen_idat_header:

            # TODO: write header idat file
            self.write_idat_header(
                testParamsHeaderStruct, licenseFileName, output_dir, libHeader
            )

        staticBufferAttribute = '__attribute__((section(".staticData"))) static '

        # metadata for each test case
        testParamsSourceStruct = []

        # Process each test case
        for i in range(0, numTestCases):

            testCaseData = []

            # Extract parameters from csv (data frame)
            _testId = int(testCasesDf.iloc[i]["testId"])
            _testPattern = testCasesDf.iloc[i]["testPattern"]
            _outputDataLocation = testCasesDf.iloc[i]["outputDataLocation"]
            _numReps = int(testCasesDf.iloc[i]["numReps"])

            # TODO: extract kernel specific parameters from csv
            _numChannels = int(testCasesDf.iloc[i]["numChannels"])
            _blockSize = int(testCasesDf.iloc[i]["blockSize"])
            _dataType = testCasesDf.iloc[i]["dataType"]

            # The node runs numBlocks consecutive exec() calls of blockSize samples each, carrying its
            # state across them; the model processes all numSamples in one call from rest.
            _numBlocks = int(testCasesDf.iloc[i]["numBlocks"])
            _numSamples = _blockSize * _numBlocks

            # csvData = [_testId, _testPattern, _outputDataLocation, _numReps, _numChannels, _blockSize, _dataType]

            # get entire row of data
            csvData = [testCasesDf.iloc[i][c] for c in testParams]

            # Expander parameters given in the csv row, or None
            csvParams = designed_cases.csv_params(_testId, testCasesDf.iloc[i], int(testCasesDf.iloc[i]["numChannels"]))

            # A WAV file name in testPattern selects file input. The header field is a C
            # identifier, and the data is still compiled in, so emit STATIC there instead.
            isWavCase = designed_cases.is_wav_pattern(_testPattern)
            if isWavCase:
                csvData[testParams.index("testPattern")] = "STATIC"

            testCaseData = testCaseData + csvData

            # Update the instance variables for blockSize and numChannels
            self._blockSize = _numSamples
            self._numChannels = _numChannels

            # Update the converter parameters
            self._db20_converter._inChannels = _numChannels
            self._db20_converter._inSamples = _numSamples
            self._undb20_converter._inChannels = _numChannels
            self._undb20_converter._inSamples = _numSamples

            if isWavCase:

                # File case: the first numSamples samples of the WAV are the test vector.
                fs, xFile, params = designed_cases.build_wav_pattern(
                    _testId, str(_testPattern).strip(), _numChannels, _numSamples, csvParams
                )
                threshold_dB, ratio, kneeWidth_dB, attackCoeff, releaseCoeff, holdSamples = params
                x = np.round(xFile[:, :_numSamples], 6)

            elif _testId in designed_cases.DESIGNED_CASES:

                # Deterministic algorithm case: signal and parameters are designed,
                # not drawn. See designed_cases.py for what each one pins down.
                x, threshold_dB, ratio, kneeWidth_dB, attackCoeff, releaseCoeff, holdSamples = (
                    designed_cases.build(_testId, _numChannels, _numSamples)
                )

            else:

                # Geometry case: random sine, but seeded PER TEST CASE from the testId.
                # Seeding is what makes the emitted vectors a reference at all - test_data
                # is gitignored and regenerated per developer per build, so an unseeded
                # generator leaves nothing to bisect against and makes coverage of the
                # rarer parameter draws (a knee width that rounds to 0, for instance)
                # a matter of luck. Keying the seed on testId rather than a global
                # sequence keeps each case independent of iteration order and of any
                # cases added before it.
                rng = np.random.default_rng(_testId)

                amplitude    = rng.uniform(1.0, 2.5, _numChannels)
                frequency    = rng.uniform(2, 20, _numChannels)
                phase_shift  = rng.uniform(0, 2 * np.pi, _numChannels)
                threshold_dB = np.round(rng.uniform(-30, -3, _numChannels), 0)
                ratio        = np.round(rng.uniform(1, 10, _numChannels), 1)
                kneeWidth_dB = np.round(rng.uniform(0, 15, _numChannels), 0)
                attackCoeff  = np.round(rng.uniform(0.1, 0.9, _numChannels), 1)
                releaseCoeff = np.round(rng.uniform(0.1, 0.9, _numChannels), 1)
                holdSamples  = np.round(rng.uniform(0, 8, _numChannels), 0)

                _, x = AUDIOLIB_utils.generate_sine_wave(
                    amplitude=amplitude,
                    num_points=_numSamples,
                    num_channels=_numChannels,
                    frequency=frequency,
                    phase_shift=phase_shift,
                )

                # Keep |x| >= 0.5 (-6 dBFS): the expansion gain then never falls below -27 dB at the
                # drawn ratios, inside the range the C7524 undB20 handles (it returns 0 below -37.9 dB).
                x = np.round(x + amplitude[:, np.newaxis] + 0.5, 6)

            # Parameters filled in the csv row override the designed / random ones
            if csvParams is not None and not isWavCase:
                threshold_dB, ratio, kneeWidth_dB, attackCoeff, releaseCoeff, holdSamples = csvParams

            # Interleave the data
            x = x.T

            # Process all numBlocks blocks through the expander model in one call.
            # gainStateOut / holdStateOut are what the node's pGainState / pHoldState buffers
            # must hold after its last exec(), which is what makes them comparable to the kernel.
            y, gainStateOut, holdStateOut = self.exec(
                x=x,
                threshold_dB=threshold_dB,
                ratio=ratio,
                kneeWidth_dB=kneeWidth_dB,
                attackCoeff=attackCoeff,
                releaseCoeff=releaseCoeff,
                holdSamples=holdSamples,
            )

            # Bypass copies the input to the output, leaving the expander gain unapplied. The
            # node's exec() takes the bypassCopy() path and never runs the gain computer, so the
            # envelope state is left untouched too - hence the zeroed gainStateOut / holdStateOut.
            if int(testCasesDf.iloc[i]["bypassMode"]):
                y = x.copy()
                gainStateOut = np.zeros(_numChannels)
                holdStateOut = np.zeros(_numChannels)

            if isWavCase:
                self.write_wav_output(
                    _testId,
                    str(_testPattern).strip(),
                    fs,
                    xFile,
                    (threshold_dB, ratio, kneeWidth_dB, attackCoeff, releaseCoeff, holdSamples),
                    bypass=int(testCasesDf.iloc[i]["bypassMode"]) != 0,
                )

            # Define the test buffer parameters metadata structure (keep same order as struct definition)
            testCaseBufferStruct = [
                [
                    x.flatten(),
                    f"staticRefInCase{_testId}",
                    "float",
                    "{:.6f}",
                    staticBufferAttribute,
                ],
                [
                    y.flatten(),
                    f"staticRefOutCase{_testId}",
                    "float",
                    "{:.9g}",
                    staticBufferAttribute,
                ],
                [
                    gainStateOut,
                    f"staticRefGainCase{_testId}",
                    "float",
                    "{:.9g}",
                    staticBufferAttribute,
                ],
                [
                    holdStateOut,
                    f"staticRefHoldCase{_testId}",
                    "float",
                    "{:.9g}",
                    staticBufferAttribute,
                ],
                [
                    threshold_dB,
                    f"staticRefThresholdCase{_testId}",
                    "float",
                    "{:.9g}",
                    staticBufferAttribute,
                ],
                [
                    ratio,
                    f"staticRefRatioCase{_testId}",
                    "float",
                    "{:.9g}",
                    staticBufferAttribute,
                ],
                [
                    kneeWidth_dB,
                    f"staticRefKneeWidthCase{_testId}",
                    "float",
                    "{:.9g}",
                    staticBufferAttribute,
                ],
                [
                    attackCoeff,
                    f"staticRefAttackCoeffCase{_testId}",
                    "float",
                    "{:.9g}",
                    staticBufferAttribute,
                ],
                [
                    releaseCoeff,
                    f"staticRefReleaseCoeffCase{_testId}",
                    "float",
                    "{:.9g}",
                    staticBufferAttribute,
                ],
                [
                    holdSamples,
                    f"staticRefHoldSamplesCase{_testId}",
                    "float",
                    "{:.9g}",
                    staticBufferAttribute,
                ],
            ]

            # Write the data to a static header file
            header_file_path = os.path.join(
                outputStaticData, f"staticRefCase{_testId}.h"
            )

            # extract the data arrays from metadata structure
            arrayData = [inner_list[0] for inner_list in testCaseBufferStruct]
            arrayNames = [inner_list[1] for inner_list in testCaseBufferStruct]
            dataTypes = [inner_list[2] for inner_list in testCaseBufferStruct]
            formatStrs = [inner_list[3] for inner_list in testCaseBufferStruct]
            sectionAttributes = [inner_list[4] for inner_list in testCaseBufferStruct]

            self.write_arrays_to_header(
                data_arrays=arrayData,
                array_names=arrayNames,
                data_types=dataTypes,
                output_path=header_file_path,
                section_attributes=sectionAttributes,
                format_strs=formatStrs,
                indent=True,
                indent_params=["-nut", "-i4", "-l100"],
            )

            # append to test case data struct
            testCaseData += arrayNames

            structEntry = dict(zip(testParamHeaderKeys, testCaseData))

            # add test case to struct containing all test cases
            testParamsSourceStruct.append(structEntry)

            print(f"Wrote data to static header file: {header_file_path}")

        # write source idat file
        self.write_idat_source(testParamsSourceStruct, licenseFileName, output_dir)
