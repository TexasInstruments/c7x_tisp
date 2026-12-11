// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include DSPLIB
#include <cmath>
#include <cstdint>
#include <dsplib.h>

// include test infrastructure provided by DSPLIB
#include "../common/TISP_test.h"
#include "../common/TISP_unit_test_l2_heap.hpp"

// include test data for this kernel
#include "TISP_butterworthFilter.hpp"
#include "TISP_butterworthFilter_idat.h"
#include "common/DSPLIB_types.h"
#include <TISP_ErrorCtxt.hpp>

#define L2SRAM_HEAP_SIZE (800 * 1024) // 800 KB
#if defined(__C7504__) || defined(__C7524__)

__attribute__((section(".l2sramaux"), aligned(64))) int8_t  l2auxBuffer[TISP_L2_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t    ddrBuffer[2048 * 1024];
__attribute__((section(".l2sramData"), aligned(64))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];

#else
__attribute__((section(".msmcData"), aligned(64))) int8_t   msmcBuffer[TISP_L3_RESULTS_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t    ddrBuffer[2048 * 1024];
__attribute__((section(".l2sramData"), aligned(64))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#endif

int16_t volatile volatileSum = 0; // use volatile to keep compiler from removing this operation

/* Number of node runs of the idat test cases: a case with biquadForm 0 runs once per form */
static int32_t numRuns = 0;

template <typename T>
std::unique_ptr<TISP::VirtualOp>
TISP_butterworthFilter_createNode(void                                                  *pIn,
                                  void                                                  *pOut,
                                  void                                                  *pState,
                                  void                                                  *pCoeffs,
                                  void                                                  *pRampState,
                                  size_t                                                 coeffsSize,
                                  size_t                                                 rampStateSize,
                                  size_t                                                 numStates,
                                  size_t                                                 numChannels,
                                  size_t                                                 dataSize,
                                  size_t                                                 strideIn,
                                  size_t                                                 strideOut,
                                  size_t                                                 stateRows,
                                  const TISP::DSPLIB::ButterworthFilterConfig           *pConfig,
                                  const TISP::DSPLIB::ButterworthFilterTunableParams<T> *pDefaultParams,
                                  TISP::ErrorCtxt                                       &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, numChannels, dataSize, strideIn, 1U};
   const TISP::TISP_BufDesc2D outDesc = {pOut, TISP::ElementDType<T>::value, numChannels, dataSize, strideOut, 1U};
   const TISP::TISP_BufDesc2D stateDescs[3] = {
       {pState, TISP::ElementDType<T>::value, numChannels, stateRows, numChannels * sizeof(T), 1U},
       {pCoeffs, TISP::ElementDType<T>::value, coeffsSize, 1U, coeffsSize * sizeof(T), 1U},
       {pRampState, TISP::ElementDType<T>::value, rampStateSize, 1U, rampStateSize * sizeof(T), 1U}};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDescs[0], numStates};

   return std::make_unique<TISP::DSPLIB::ButterworthFilter<T>>(&inputs, &outputs, &states, pConfig, pDefaultParams,
                                                               "ButterworthFilter", 0, errorCtx);
}

/* getParams with a null value must fail but still report the size it needs, and a NaN cutoff, alone or inside a kAll
 * payload, must be rejected without changing the node's params. Returns true on the expected behaviour. */
static bool TISP_butterworthFilter_checkParamApi(TISP::VirtualOp *k0)
{
   using TunableParams = TISP::DSPLIB::ButterworthFilterTunableParams<float>;
   TISP::ErrorCtxt errorCtx;
   TunableParams   before;
   size_t          size = sizeof(before);

   const uint16_t kBypass = static_cast<uint16_t>(TISP::DSPLIB::ButterworthFilterParamId::kBypass);
   const uint16_t kCutoff = static_cast<uint16_t>(TISP::DSPLIB::ButterworthFilterParamId::kCutoff);
   const uint16_t kAll    = static_cast<uint16_t>(TISP::DSPLIB::ButterworthFilterParamId::kAll);
   k0->getParams(kAll, &before, &size, errorCtx);
   errorCtx.reset();

   size          = 0U;
   bool sizePass = !k0->getParams(kBypass, nullptr, &size, errorCtx) && (size == sizeof(uint32_t));
   errorCtx.reset();
   size     = 0U;
   sizePass = sizePass && !k0->getParams(kCutoff, nullptr, &size, errorCtx) && (size == sizeof(float));
   errorCtx.reset();
   size     = 0U;
   sizePass = sizePass && !k0->getParams(kAll, nullptr, &size, errorCtx) && (size == sizeof(TunableParams));
   errorCtx.reset();
   if (!sizePass) {
      printf("\ngetParams with a null value did not report the required size\n");
   }

   // the only float tunable on its own, then inside kAll
   float notANum = NAN;
   bool  nanPass = !k0->setParams(kCutoff, &notANum, sizeof(notANum), errorCtx);
   errorCtx.reset();
   TunableParams params;
   size = sizeof(params);
   k0->getParams(kAll, &params, &size, errorCtx);
   params.cutoff = NAN;
   nanPass       = nanPass && errorCtx.isSuccess() && !k0->setParams(kAll, &params, sizeof(params), errorCtx);
   errorCtx.reset();

   TunableParams readBack;
   size = sizeof(readBack);
   k0->getParams(kAll, &readBack, &size, errorCtx);
   nanPass = nanPass && errorCtx.isSuccess() && (memcmp(&readBack, &before, sizeof(before)) == 0);
   if (!nanPass) {
      printf("\nNaN params were accepted, or the params changed\n");
   }
   return sizePass && nanPass;
}

/* Applies the idat update u of a test case with setParams. Returns true when the node accepts or rejects it as the
 * test case expects. */
static bool
TISP_butterworthFilter_applyUpdate(TISP::VirtualOp *k0, const TISP_butterworthFilter_testParams_t &prm, uint32_t u)
{
   TISP::DSPLIB::ButterworthFilterTunableParams<float> params;
   params.cutoff     = prm.updateCutoff[u];
   params.filterType = prm.updateFilterType[u];
   params.bypassMode = prm.updateBypassMode[u];

   TISP::ErrorCtxt errorCtx;
   bool            accepted = false;
   switch (static_cast<TISP::DSPLIB::ButterworthFilterParamId>(prm.updateParamId[u])) {
   case TISP::DSPLIB::ButterworthFilterParamId::kBypass:
      accepted = k0->setParams(prm.updateParamId[u], &params.bypassMode, sizeof(params.bypassMode), errorCtx);
      break;
   case TISP::DSPLIB::ButterworthFilterParamId::kCutoff:
      accepted = k0->setParams(prm.updateParamId[u], &params.cutoff, sizeof(params.cutoff), errorCtx);
      break;
   case TISP::DSPLIB::ButterworthFilterParamId::kFilterType:
      accepted = k0->setParams(prm.updateParamId[u], &params.filterType, sizeof(params.filterType), errorCtx);
      break;
   default:
      accepted = k0->setParams(prm.updateParamId[u], &params, sizeof(params), errorCtx);
      break;
   }

   const bool expectReject = (prm.expectError == (2U + u));
   if (accepted == expectReject) {
      printf("\nupdate %u was %s: %s\n", u + 1U, accepted ? "accepted" : "rejected", errorCtx.getMessage());
   }
   return accepted != expectReject;
}

int TISP_butterworthFilter_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;
   uint32_t k   = 0;
   int32_t  run = 0;

   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_butterworthFilter_testParams_t *prm;
   TISP_butterworthFilter_testParams_t  currPrm;
   TISP_butterworthFilter_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_butterworthFilter");

   FILE *fpOutputCSV = fopen("TISP_butterworthFilter.csv", "w+");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, Bit Width, Parameters, order, filterType, dataSize, numChannels, "
                        "Arch cycles, Estimated cycles, Warm Cache cycles, Est/Warm cycles, "
                        "Pass/Fail, Cold Cycles, Warm Cycles, Warm Cycles WRB\n");

   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

   /* A test case with biquadForm 0 runs on every form against the same float64 reference: DF2 with the test ID, high
    * precision with ID + 2000, DF1 with ID + 3000 and TDF2 with ID + 4000 (the coverage tests below use IDs from
    * 1000). A test case with a cutoff or type update runs on its own form, against the model of that form's kernel. */
   const uint32_t kForms[4] = {static_cast<uint32_t>(DSPLIB_BIQUAD_DF2), TISP::DSPLIB::kButterworthFormHighPrecision,
                               static_cast<uint32_t>(DSPLIB_BIQUAD_DF1), static_cast<uint32_t>(DSPLIB_BIQUAD_TDF2)};
   const uint32_t kIdOffsets[4] = {0U, 2000U, 3000U, 4000U};

   for (tpi = 0; tpi < test_cases; tpi++) {
      currPrm                 = prm[tpi];
      const uint32_t numForms = (currPrm.biquadForm == 0U) ? 4U : 1U;

      for (uint32_t form = 0U; form < numForms; form++) {
         const uint32_t biquadForm = (currPrm.biquadForm == 0U) ? kForms[form] : currPrm.biquadForm;
         numReps                   = currPrm.numReps;
         testNum                   = currPrm.testID + ((currPrm.biquadForm == 0U) ? kIdOffsets[form] : 0U);

         for (repCount = 0; repCount < numReps; repCount++) {
            int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;

            /* Sometimes, depending on certain compile flags, the test will be
             * marked PASS even if no comparison is done. This flag is to detect
             * if a comparison was done or not                                   */
            int32_t comparisonDone = 0;

            currentTestFail = 0;

            const uint32_t numExecReps = currPrm.numExecReps;
            const uint32_t numStages   = (currPrm.order + 1U) / 2U;
            const uint32_t stateRows   = numStages * ((biquadForm == static_cast<uint32_t>(DSPLIB_BIQUAD_DF1))
                                                          ? static_cast<uint32_t>(DSPLIB_NUM_STATE_VARS_DF1)
                                                          : static_cast<uint32_t>(DSPLIB_NUM_STATE_VARS_DF2));

            DSPLIB_bufParams2D_t bufParamsIn;
            DSPLIB_bufParams2D_t bufParamsOut;

            bufParamsIn.data_type = DSPLIB_FLOAT32;
            bufParamsIn.dim_x     = currPrm.numChannels;
            bufParamsIn.dim_y     = currPrm.dataSize;
            bufParamsIn.stride_y  = currPrm.dataPitch;

            bufParamsOut.data_type = DSPLIB_FLOAT32;
            bufParamsOut.dim_x     = currPrm.numChannels;
            bufParamsOut.dim_y     = currPrm.dataSize;
            bufParamsOut.stride_y  = currPrm.dataPitch;

            TISP::DSPLIB::ButterworthFilterConfig config;
            config.order         = currPrm.order;
            config.sampleRate    = currPrm.sampleRate;
            config.biquadForm    = biquadForm;
            config.smoothingTime = currPrm.smoothingTime;

            TISP::DSPLIB::ButterworthFilterTunableParams<float> defaultParams;
            defaultParams.cutoff     = currPrm.cutoff;
            defaultParams.filterType = currPrm.filterType;

            // the state descriptors the config needs: [2], the ramp state, only for a direct form with a ramp
            const size_t coeffsSize =
                TISP::DSPLIB::ButterworthFilter<float>::calcCoeffsSize(currPrm.numChannels, config);
            const size_t rampStateSize =
                TISP::DSPLIB::ButterworthFilter<float>::calcRampStateSize(currPrm.numChannels, config);
            const size_t numStates = (rampStateSize > 0U) ? 3U : 2U;

            const size_t inBlockBytes  = static_cast<size_t>(bufParamsIn.dim_y) * bufParamsIn.stride_y;
            const size_t outBlockBytes = static_cast<size_t>(bufParamsOut.dim_y) * bufParamsOut.stride_y;
            const size_t stateBytes    = static_cast<size_t>(stateRows) * currPrm.numChannels * sizeof(float);

            auto pIn        = myL2Heap.allocate64ByteAligned<uint8_t>(numExecReps * inBlockBytes);
            auto pOut       = myL2Heap.allocate64ByteAligned<uint8_t>(numExecReps * outBlockBytes);
            auto pFilterVar = myL2Heap.allocate64ByteAligned<uint8_t>(stateBytes);
            auto pCoeffs    = myL2Heap.allocate64ByteAligned<uint8_t>((coeffsSize + 1U) * sizeof(float));
            auto pRampState = myL2Heap.allocate64ByteAligned<uint8_t>((rampStateSize + 1U) * sizeof(float));

            /* Only run the test if the buffer allocations fit in the heap */
            if (pIn.get() && pOut.get() && pFilterVar.get() && pCoeffs.get() && pRampState.get()) {

               // Initialize input buffer, numExecReps blocks one after the other
               TI_fillBuffer_float(currPrm.testPattern, 0, pIn.get(), currPrm.staticIn, bufParamsIn.dim_x,
                                   numExecReps * bufParamsIn.dim_y, bufParamsIn.stride_y, sizeof(DSPLIB_F32),
                                   testPatternString);
               memset(pOut.get(), 0, numExecReps * outBlockBytes);
               memset(pFilterVar.get(), 0, stateBytes);

               TISP::ErrorCtxt errorCtx;
               auto            k0 = TISP_butterworthFilter_createNode<float>(
                   pIn.get(), pOut.get(), pFilterVar.get(), pCoeffs.get(), pRampState.get(), coeffsSize, rampStateSize,
                   numStates, currPrm.numChannels, currPrm.dataSize, currPrm.dataPitch, currPrm.dataPitch, stateRows,
                   &config, &defaultParams, errorCtx);

               if (currPrm.expectError == 1U) {
                  // the constructor must reject the config; there is no output to compare
                  status_ref_vs_opt = errorCtx.isSuccess() ? TI_TEST_KERNEL_FAIL : TI_TEST_KERNEL_PASS;
                  comparisonDone    = 1;
               }
               else if (!errorCtx.isSuccess()) {
                  printf("\nError creating node: %s\n", errorCtx.getMessage());
               }
               else {
                  // cold run of the first block, then the state is cleared and every block is run once more, timed warm
                  TI_profile_start(TI_PROFILE_KERNEL_OPT);
                  DSPLIB_asm(" MARK 2");
                  k0->exec();
                  DSPLIB_asm(" MARK 3");
                  TI_profile_stop();

                  k0->cleanInternalBuffers();
                  TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);
                  TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);
                  DSPLIB_asm(" MARK 4");
                  k0->exec();
                  DSPLIB_asm(" MARK 5");
                  TI_profile_stop();

                  k0->cleanInternalBuffers();
                  TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);
                  DSPLIB_asm(" MARK 6");
                  k0->exec();
                  DSPLIB_asm(" MARK 7");
                  TI_profile_stop();

                  // the timed runs above used block 0 and the state was cleared after them: run the real sequence,
                  // with the updates of the test case before their blocks
                  k0->cleanInternalBuffers();
                  for (uint32_t blk = 0; blk < numExecReps; blk++) {
                     for (uint32_t u = 0U; u < TISP_BUTTERWORTHFILTER_NUM_UPDATES; u++) {
                        if ((currPrm.updateBlock[u] != 0U) && (currPrm.updateBlock[u] == blk) &&
                            !TISP_butterworthFilter_applyUpdate(k0.get(), currPrm, u)) {
                           currentTestFail = 1;
                        }
                     }
                     TISP::SetAddr_t addrs{};
                     addrs.src[0] = pIn.get() + (blk * inBlockBytes);
                     addrs.dst[0] = pOut.get() + (blk * outBlockBytes);
                     k0->setAddr(addrs, TISP::kAddrModeInOut);
                     k0->exec();
                  }

                  {
                     // get output to L1D
                     int16_t outSum   = 0;
                     int8_t *pOutTemp = (int8_t *) pOut.get(); // treat output as bytes to be data type agnostic
                     for (k = 0; k < bufParamsOut.dim_x; k++) {
                        outSum += *pOutTemp;
                        pOutTemp++;
                     }
                     volatileSum = outSum;
                  }

                  /* Compare the reference (float64 Butterworth from poles and zeros, or the model of the form's
                   * kernel for a test case with updates) and the node output, block by block */
                  if (currPrm.staticOut != nullptr) {
                     status_ref_vs_opt = TI_TEST_KERNEL_PASS;
                     for (uint32_t blk = 0; blk < numExecReps; blk++) {
                        const float *pRefBlk = static_cast<const float *>(currPrm.staticOut) +
                                               (static_cast<size_t>(blk) * bufParamsOut.dim_y * bufParamsOut.dim_x);
                        const int32_t st = TI_compare_mem_roi2DStatic_float(
                            (void *) (pOut.get() + (blk * outBlockBytes)), (void *) pRefBlk, 0, currPrm.tolerance,
                            bufParamsOut.dim_x, bufParamsOut.dim_y, bufParamsOut.stride_y, sizeof(DSPLIB_F32));
                        if (st == TI_TEST_KERNEL_FAIL) {
                           status_ref_vs_opt = TI_TEST_KERNEL_FAIL;
                        }
                     }
                     comparisonDone = 1;
                  }
                  else {
                     /* Set to pass since it wasn't supposed to run. */
                     status_ref_vs_opt = TI_TEST_KERNEL_PASS;
                  }

                  // after the output checks, so that a rejected-param failure cannot change the blocks compared above
                  if (!TISP_butterworthFilter_checkParamApi(k0.get())) {
                     currentTestFail = 1;
                  }
               }

               /* Set the 'fail' flag based on test vector comparison results */
               currentTestFail =
                   ((status_ref_vs_opt == TI_TEST_KERNEL_FAIL) || (comparisonDone == 0) || (currentTestFail == 1)) ? 1
                                                                                                                   : 0;

               fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

               pProfile[3 * run]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
               pProfile[3 * run + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
               pProfile[3 * run + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);
               run++;

               sprintf(desc,
                       "%s generated input | biquadForm = %d, order = %d, filterType = %d, Data size = %d, "
                       "numChannels = %d",
                       testPatternString, biquadForm, currPrm.order, currPrm.filterType, currPrm.dataSize,
                       currPrm.numChannels);

               fprintf(fpOutputCSV,
                       "butterworthFilter, %d, %d, %d, biquadForm:%d order:%d filterType:%d dataSize:%d "
                       "numChannels:%d, %d, %d, %d, %d, %lu, %lu, %lu, %.2f, %d, %d, %d, %d\n",
                       testNum, currPrm.testPattern, DSPLIB_sizeof(bufParamsIn.data_type) * 8, biquadForm,
                       currPrm.order, currPrm.filterType, currPrm.dataSize, currPrm.numChannels, currPrm.order,
                       currPrm.filterType, currPrm.dataSize, currPrm.numChannels, archCycles, estCycles,
                       cycles[TI_PROFILE_KERNEL_OPT_WARM], 0.0, !currentTestFail, pProfile[3 * (run - 1)],
                       pProfile[3 * (run - 1) + 1], pProfile[3 * (run - 1) + 2]);

               TI_profile_add_test(testNum, currPrm.dataSize * currPrm.numChannels * numStages, archCycles, estCycles,
                                   currentTestFail, desc);
               TISP::handleAllocator().reset();
               TISP::nodeAllocator().reset();
            }
            else {
               sprintf(desc, "biquadForm=%d, order=%d, filterType=%d, dataSize=%d, numChannels=%d", biquadForm,
                       currPrm.order, currPrm.filterType, currPrm.dataSize, currPrm.numChannels);
               TI_profile_skip_test(desc);
            } // end of memory allocation successful?
         }    // end repetitions
      }       // end forms
   }          // end idat test cases

   numRuns = run;

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

/* Coverage tests: construction errors, runtime parameter updates and bypass. IDs from 1000. Two nodes that run the same
 * float32 recursion on the same coefficients give bit-identical output, so the checks compare node outputs. */

constexpr size_t kCoverageRows  = 64U;
constexpr size_t kCoverageCh    = 4U;
constexpr size_t kCoveragePitch = kCoverageCh * sizeof(float);
/* Largest state rows (DF1, 4 stages x 4), coefficients (high precision with a ramp, 4 x 5 x 4) and ramp state (3 x 5 x
 * 4) of the coverage nodes */
constexpr size_t kCoverageStateRows  = 16U;
constexpr size_t kCoverageCoeffs     = 80U;
constexpr size_t kCoverageRampFloats = 60U;

alignas(64) static float coverageIn[kCoverageRows * kCoverageCh];
alignas(64) static float coverageOut[2][kCoverageRows * kCoverageCh];
alignas(64) static float coverageState[2][kCoverageStateRows * kCoverageCh];
alignas(64) static float coverageCoeffs[2][kCoverageCoeffs];
alignas(64) static float coverageRamp[2][kCoverageRampFloats];

/* Builds coverage node idx (0 or 1) on its own cleared output and state buffers, with the state descriptors its config
 * needs. */
static std::unique_ptr<TISP::VirtualOp> TISP_butterworthFilter_createCoverageNode(size_t           idx,
                                                                                  uint32_t         order,
                                                                                  float            sampleRate,
                                                                                  float            cutoff,
                                                                                  uint32_t         filterType,
                                                                                  uint32_t         bypassMode,
                                                                                  uint32_t         biquadForm,
                                                                                  float            smoothingTime,
                                                                                  TISP::ErrorCtxt &errorCtx)
{
   TISP::DSPLIB::ButterworthFilterConfig               config;
   TISP::DSPLIB::ButterworthFilterTunableParams<float> params;
   config.order         = order;
   config.sampleRate    = sampleRate;
   config.biquadForm    = biquadForm;
   config.smoothingTime = smoothingTime;
   params.cutoff        = cutoff;
   params.filterType    = filterType;
   params.bypassMode    = bypassMode;

   const size_t stateRows = ((order + 1U) / 2U) * ((biquadForm == static_cast<uint32_t>(DSPLIB_BIQUAD_DF1)) ? 4U : 2U);
   const size_t rampStateSize = TISP::DSPLIB::ButterworthFilter<float>::calcRampStateSize(kCoverageCh, config);

   memset(coverageOut[idx], 0, sizeof(coverageOut[idx]));
   memset(coverageState[idx], 0, sizeof(coverageState[idx]));
   return TISP_butterworthFilter_createNode<float>(
       coverageIn, coverageOut[idx], coverageState[idx], coverageCoeffs[idx], coverageRamp[idx], kCoverageCoeffs,
       kCoverageRampFloats, (rampStateSize > 0U) ? 3U : 2U, kCoverageCh, kCoverageRows, kCoveragePitch, kCoveragePitch,
       stateRows, &config, &params, errorCtx);
}

/* Records one coverage check as a test case. */
static void TISP_butterworthFilter_addCoverage(const char *name, bool pass, int32_t &testNum, int32_t &fail)
{
   sprintf(desc, "coverage: %s", name);
   TI_profile_add_test(testNum, 1, 0, 0, pass ? 0 : 1, desc);
   testNum++;
   if (!pass) {
      fail = 1;
      printf("coverage FAIL: %s\n", name);
   }
}

/* true when the two coverage outputs are bit-identical */
static bool TISP_butterworthFilter_coverageOutputsEqual()
{
   return memcmp(coverageOut[0], coverageOut[1], sizeof(coverageOut[0])) == 0;
}

int TISP_butterworthFilter_coverage()
{
   int32_t testNum = 1000;
   int32_t fail    = 0;
   using Id        = TISP::DSPLIB::ButterworthFilterParamId;

   const uint32_t kHp  = TISP::DSPLIB::kButterworthFormHighPrecision;
   const uint32_t kDf1 = static_cast<uint32_t>(DSPLIB_BIQUAD_DF1);
   const uint32_t kDf2 = static_cast<uint32_t>(DSPLIB_BIQUAD_DF2);

   for (size_t i = 0; i < kCoverageRows * kCoverageCh; i++) {
      coverageIn[i] = static_cast<float>(static_cast<int>(i * 7U % 13U) - 6) * 0.1F;
   }

   // construction errors
   {
      struct {
         const char *name;
         uint32_t    order;
         float       sampleRate;
         float       cutoff;
         uint32_t    filterType;
         uint32_t    bypassMode;
         uint32_t    biquadForm;
         float       smoothingTime;
      } const rejected[] = {
          {"order 0 rejected", 0U, 48000.0F, 1000.0F, 0U, 0U, kHp, 10.0F},
          {"order 9 rejected", 9U, 48000.0F, 1000.0F, 0U, 0U, kHp, 10.0F},
          {"sample rate 0 rejected", 4U, 0.0F, 1000.0F, 0U, 0U, kHp, 10.0F},
          {"sample rate NaN rejected", 4U, NAN, 1000.0F, 0U, 0U, kHp, 10.0F},
          {"cutoff infinity rejected", 4U, 48000.0F, INFINITY, 0U, 0U, kHp, 10.0F},
          {"cutoff NaN rejected", 4U, 48000.0F, NAN, 0U, 0U, kHp, 10.0F},
          {"cutoff below 1 Hz rejected", 4U, 48000.0F, 0.5F, 0U, 0U, kDf2, 10.0F},
          {"cutoff above 0.49 fs rejected", 4U, 48000.0F, 23600.0F, 0U, 0U, kDf2, 10.0F},
          {"cutoff float32 cannot hold rejected", 8U, 192000.0F, 1.1F, 0U, 0U, kHp, 10.0F},
          {"filter type 3 rejected", 4U, 48000.0F, 1000.0F, 3U, 0U, kHp, 10.0F},
          {"even order all-pass rejected", 4U, 48000.0F, 1000.0F, 2U, 0U, kHp, 10.0F},
          {"bypass 2 rejected", 4U, 48000.0F, 1000.0F, 0U, 2U, kHp, 10.0F},
          {"biquadForm 0 (TIF) rejected", 4U, 48000.0F, 1000.0F, 0U, 0U, 0U, 10.0F},
          {"biquadForm 5 rejected", 4U, 48000.0F, 1000.0F, 0U, 0U, 5U, 10.0F},
          {"negative smoothingTime rejected", 4U, 48000.0F, 1000.0F, 0U, 0U, kDf2, -1.0F},
          {"smoothingTime NaN rejected", 4U, 48000.0F, 1000.0F, 0U, 0U, kHp, NAN},
      };
      for (const auto &c : rejected) {
         TISP::ErrorCtxt e;
         auto n = TISP_butterworthFilter_createCoverageNode(0U, c.order, c.sampleRate, c.cutoff, c.filterType,
                                                            c.bypassMode, c.biquadForm, c.smoothingTime, e);
         TISP_butterworthFilter_addCoverage(c.name, !e.isSuccess(), testNum, fail);
      }
   }
   {
      TISP::ErrorCtxt                                     e;
      TISP::DSPLIB::ButterworthFilterTunableParams<float> tp;
      TISP::DSPLIB::ButterworthFilterConfig               cfg;
      cfg.order      = 4U;
      cfg.sampleRate = 48000.0F;
      TISP::DSPLIB::ButterworthFilter<float> n1(nullptr, nullptr, nullptr, &cfg, &tp, "bw", 0, e);
      TISP_butterworthFilter_addCoverage("null input list rejected", !e.isSuccess(), testNum, fail);
      TISP::ErrorCtxt                        e2;
      TISP::DSPLIB::ButterworthFilter<float> n2(nullptr, nullptr, nullptr, nullptr, &tp, "bw", 0, e2);
      TISP_butterworthFilter_addCoverage("null config rejected", !e2.isSuccess(), testNum, fail);
      TISP::ErrorCtxt                        e3;
      TISP::DSPLIB::ButterworthFilter<float> n3(nullptr, nullptr, nullptr, &cfg, nullptr, "bw", 0, e3);
      TISP_butterworthFilter_addCoverage("null default params rejected", !e3.isSuccess(), testNum, fail);
   }

   // state descriptors: the rows of the form, the coefficient size, and only the descriptors the config uses
   {
      TISP::DSPLIB::ButterworthFilterConfig               cfg;
      TISP::DSPLIB::ButterworthFilterTunableParams<float> tp;
      cfg.order      = 4U;
      cfg.sampleRate = 48000.0F;
      cfg.biquadForm = kDf1;
      TISP::ErrorCtxt e0;
      auto            n0 = TISP_butterworthFilter_createNode<float>(
          coverageIn, coverageOut[0], coverageState[0], coverageCoeffs[0], coverageRamp[0], kCoverageCoeffs,
          kCoverageRampFloats, 3U, kCoverageCh, kCoverageRows, kCoveragePitch, kCoveragePitch, 4U, &cfg, &tp, e0);
      TISP_butterworthFilter_addCoverage("DF1 with 2 state rows per stage rejected", !e0.isSuccess(), testNum, fail);

      cfg.biquadForm = kHp;
      TISP::ErrorCtxt e1;
      auto            n1 = TISP_butterworthFilter_createNode<float>(
          coverageIn, coverageOut[0], coverageState[0], coverageCoeffs[0], coverageRamp[0],
          TISP::DSPLIB::ButterworthFilter<float>::calcCoeffsSize(kCoverageCh, cfg) - 1U, 0U, 2U, kCoverageCh,
          kCoverageRows, kCoveragePitch, kCoveragePitch, 4U, &cfg, &tp, e1);
      TISP_butterworthFilter_addCoverage("coefficient buffer smaller than calcCoeffsSize rejected", !e1.isSuccess(),
                                         testNum, fail);

      cfg.biquadForm = kDf2;
      TISP::ErrorCtxt e2;
      auto            n2 = TISP_butterworthFilter_createNode<float>(
          coverageIn, coverageOut[0], coverageState[0], coverageCoeffs[0], coverageRamp[0], kCoverageCoeffs,
          kCoverageRampFloats, 2U, kCoverageCh, kCoverageRows, kCoveragePitch, kCoveragePitch, 4U, &cfg, &tp, e2);
      TISP_butterworthFilter_addCoverage("direct form with a ramp and no ramp state rejected", !e2.isSuccess(), testNum,
                                         fail);

      // the configs without a ramp state take two descriptors
      cfg.smoothingTime = 0.0F;
      TISP::ErrorCtxt e3;
      auto            n3 = TISP_butterworthFilter_createNode<float>(
          coverageIn, coverageOut[0], coverageState[0], coverageCoeffs[0], nullptr, kCoverageCoeffs, 0U, 2U,
          kCoverageCh, kCoverageRows, kCoveragePitch, kCoveragePitch, 4U, &cfg, &tp, e3);
      cfg.biquadForm    = kHp;
      cfg.smoothingTime = 10.0F;
      TISP::ErrorCtxt e4;
      auto            n4 = TISP_butterworthFilter_createNode<float>(
          coverageIn, coverageOut[0], coverageState[0], coverageCoeffs[0], nullptr, kCoverageCoeffs, 0U, 2U,
          kCoverageCh, kCoverageRows, kCoveragePitch, kCoveragePitch, 4U, &cfg, &tp, e4);
      TISP_butterworthFilter_addCoverage("DF2 without a ramp and high precision take two state descriptors",
                                         e3.isSuccess() && e4.isSuccess(), testNum, fail);

      // sizes: S = 2 stages, 5 S floats of coefficients (x 4 for high precision with a ramp), 3 x 5 S of ramp state
      cfg.order          = 4U;
      const size_t hpOn  = TISP::DSPLIB::ButterworthFilter<float>::calcCoeffsSize(kCoverageCh, cfg);
      const size_t hpRmp = TISP::DSPLIB::ButterworthFilter<float>::calcRampStateSize(kCoverageCh, cfg);
      cfg.smoothingTime  = 0.0F;
      const size_t hpOff = TISP::DSPLIB::ButterworthFilter<float>::calcCoeffsSize(kCoverageCh, cfg);
      cfg.biquadForm     = kDf1;
      cfg.smoothingTime  = 10.0F;
      const size_t dfOn  = TISP::DSPLIB::ButterworthFilter<float>::calcCoeffsSize(kCoverageCh, cfg);
      const size_t dfRmp = TISP::DSPLIB::ButterworthFilter<float>::calcRampStateSize(kCoverageCh, cfg);
      cfg.smoothingTime  = 0.0F;
      const size_t dfOff = TISP::DSPLIB::ButterworthFilter<float>::calcRampStateSize(kCoverageCh, cfg);
      TISP_butterworthFilter_addCoverage("calcCoeffsSize and calcRampStateSize",
                                         (hpOff == 10U) && (hpOn == 40U) && (hpRmp == 0U) && (dfOn == 10U) &&
                                             (dfRmp == 30U) && (dfOff == 0U),
                                         testNum, fail);
   }

   // a cutoff or filter type update with smoothingTime 0 gives the same output as a node built with it, on DF2 and
   // high precision
   for (const uint32_t form : {kDf2, kHp}) {
      TISP::ErrorCtxt e0, e1, e2;
      auto            n0 = TISP_butterworthFilter_createCoverageNode(0U, 4U, 48000.0F, 1000.0F, 0U, 0U, form, 0.0F, e0);
      auto            n1 = TISP_butterworthFilter_createCoverageNode(1U, 4U, 48000.0F, 5000.0F, 0U, 0U, form, 0.0F, e1);
      float           c2 = 5000.0F;
      const bool      ok = n0->setParams(static_cast<uint16_t>(Id::kCutoff), &c2, sizeof(c2), e2);
      n0->exec();
      n1->exec();
      TISP_butterworthFilter_addCoverage((form == kHp) ? "high precision: setParams cutoff equals a node built with it"
                                                       : "setParams cutoff equals a node built with it",
                                         ok && TISP_butterworthFilter_coverageOutputsEqual(), testNum, fail);

      TISP::ErrorCtxt e3, e4, e5;
      auto            n2 = TISP_butterworthFilter_createCoverageNode(0U, 4U, 48000.0F, 5000.0F, 0U, 0U, form, 0.0F, e3);
      auto            n3 = TISP_butterworthFilter_createCoverageNode(1U, 4U, 48000.0F, 5000.0F, 1U, 0U, form, 0.0F, e4);
      uint32_t        t2 = 1U;
      const bool      ok2 = n2->setParams(static_cast<uint16_t>(Id::kFilterType), &t2, sizeof(t2), e5);
      n2->exec();
      n3->exec();
      TISP_butterworthFilter_addCoverage((form == kHp) ? "high precision: setParams filterType equals a node built "
                                                         "with it"
                                                       : "setParams filterType equals a node built with it",
                                         ok2 && TISP_butterworthFilter_coverageOutputsEqual(), testNum, fail);
   }

   // rejected updates keep the active filter: the output after the rejects equals a node that never saw them
   {
      TISP::ErrorCtxt e0, e1;
      auto            n0 = TISP_butterworthFilter_createCoverageNode(0U, 4U, 48000.0F, 1000.0F, 0U, 0U, kHp, 10.0F, e0);
      auto            n1 = TISP_butterworthFilter_createCoverageNode(1U, 4U, 48000.0F, 1000.0F, 0U, 0U, kHp, 10.0F, e1);
      float           nanV = NAN;
      TISP::ErrorCtxt e5;
      const bool      r5      = n0->setParams(static_cast<uint16_t>(Id::kCutoff), &nanV, sizeof(nanV), e5);
      uint32_t        badType = 7U;
      TISP::ErrorCtxt e6;
      const bool      r6 = n0->setParams(static_cast<uint16_t>(Id::kFilterType), &badType, sizeof(badType), e6);
      uint32_t        ap = 2U;
      TISP::ErrorCtxt e7;
      const bool      r7   = n0->setParams(static_cast<uint16_t>(Id::kFilterType), &ap, sizeof(ap), e7);
      float           high = 30000.0F;
      TISP::ErrorCtxt e8;
      const bool      r8 = n0->setParams(static_cast<uint16_t>(Id::kCutoff), &high, sizeof(high), e8);
      n0->exec();
      n1->exec();
      TISP_butterworthFilter_addCoverage("NaN cutoff, cutoff above 0.49 fs, bad type and even order all-pass "
                                         "rejected, filter kept",
                                         !r5 && !r6 && !r7 && !r8 && TISP_butterworthFilter_coverageOutputsEqual(),
                                         testNum, fail);

      float           c2 = 2000.0F;
      TISP::ErrorCtxt e9;
      const bool      r9 = n0->setParams(static_cast<uint16_t>(Id::kCutoff), &c2, 2U, e9);
      TISP::ErrorCtxt e10;
      const bool      r10 = n0->setParams(static_cast<uint16_t>(Id::kCutoff), nullptr, sizeof(c2), e10);
      TISP::ErrorCtxt e11;
      const bool      r11 = n0->setParams(99U, &c2, sizeof(c2), e11);
      TISP::ErrorCtxt e12;
      size_t          sz  = sizeof(c2);
      const bool      r12 = n0->getParams(99U, &c2, &sz, e12);
      TISP::ErrorCtxt e13;
      const bool      r13 = n0->getParams(static_cast<uint16_t>(Id::kCutoff), &c2, nullptr, e13);
      sz                  = 2U;
      TISP::ErrorCtxt e14;
      const bool      r14 = n0->getParams(static_cast<uint16_t>(Id::kCutoff), &c2, &sz, e14);
      TISP_butterworthFilter_addCoverage("short size, null value and invalid id rejected",
                                         !r9 && !r10 && !r11 && !r12 && !r13 && !r14 && (sz == sizeof(float)), testNum,
                                         fail);
   }

   // a cutoff float32 cannot hold is rejected at runtime and the design kept
   {
      TISP::ErrorCtxt e0, e1, e2, e3;
      auto       n0  = TISP_butterworthFilter_createCoverageNode(0U, 8U, 192000.0F, 1000.0F, 0U, 0U, kDf1, 0.0F, e0);
      auto       n1  = TISP_butterworthFilter_createCoverageNode(1U, 8U, 192000.0F, 1000.0F, 0U, 0U, kDf1, 0.0F, e1);
      float      low = 1.1F;
      const bool r   = n0->setParams(static_cast<uint16_t>(Id::kCutoff), &low, sizeof(low), e2);
      float      got = 0.0F;
      size_t     sz  = sizeof(got);
      n0->getParams(static_cast<uint16_t>(Id::kCutoff), &got, &sz, e3);
      n0->exec();
      n1->exec();
      TISP_butterworthFilter_addCoverage("unstable cutoff rejected at runtime, design and cutoff kept",
                                         !r && (got == 1000.0F) && TISP_butterworthFilter_coverageOutputsEqual(),
                                         testNum, fail);
   }

   // getParams returns what was set, kAll round trip
   {
      TISP::ErrorCtxt e;
      auto            n  = TISP_butterworthFilter_createCoverageNode(0U, 4U, 48000.0F, 1000.0F, 0U, 0U, kHp, 10.0F, e);
      float           c2 = 5000.0F;
      uint32_t        t2 = 1U;
      TISP::ErrorCtxt e1, e2;
      n->setParams(static_cast<uint16_t>(Id::kCutoff), &c2, sizeof(c2), e1);
      n->setParams(static_cast<uint16_t>(Id::kFilterType), &t2, sizeof(t2), e2);
      float           cg  = 0.0F;
      size_t          sz  = sizeof(cg);
      uint32_t        tg  = 9U;
      size_t          sz2 = sizeof(tg);
      TISP::ErrorCtxt e3, e4;
      const bool      g1 = n->getParams(static_cast<uint16_t>(Id::kCutoff), &cg, &sz, e3);
      const bool      g2 = n->getParams(static_cast<uint16_t>(Id::kFilterType), &tg, &sz2, e4);
      TISP_butterworthFilter_addCoverage("getParams cutoff and filterType", g1 && g2 && (cg == 5000.0F) && (tg == 1U),
                                         testNum, fail);

      TISP::DSPLIB::ButterworthFilterTunableParams<float> all;
      all.cutoff     = 2000.0F;
      all.filterType = 0U;
      all.bypassMode = 0U;
      TISP::ErrorCtxt e5;
      const bool      ok5 = n->setParams(static_cast<uint16_t>(Id::kAll), &all, sizeof(all), e5);
      TISP::DSPLIB::ButterworthFilterTunableParams<float> got;
      size_t                                              szAll = sizeof(got);
      TISP::ErrorCtxt                                     e6;
      const bool ok6 = n->getParams(static_cast<uint16_t>(Id::kAll), &got, &szAll, e6);
      TISP_butterworthFilter_addCoverage(
          "setParams/getParams kAll", ok5 && ok6 && (got.cutoff == 2000.0F) && (got.filterType == 0U), testNum, fail);

      all.bypassMode = 5U;
      TISP::ErrorCtxt e7;
      const bool      r7 = n->setParams(static_cast<uint16_t>(Id::kAll), &all, sizeof(all), e7);
      TISP_butterworthFilter_addCoverage("kAll with bad bypass rejected", !r7, testNum, fail);
   }

   // state is preserved across a cutoff update: node X runs block 1, its cutoff changes, block 2 follows. Node Y starts
   // with the new cutoff but with X's state after block 1, so its block 2 output must be bit-identical
   for (const uint32_t form : {kDf1, kHp}) {
      TISP::ErrorCtxt e0, e1, e2;
      auto            nx = TISP_butterworthFilter_createCoverageNode(0U, 4U, 48000.0F, 1000.0F, 0U, 0U, form, 0.0F, e0);
      nx->exec();
      float c2 = 4000.0F;
      nx->setParams(static_cast<uint16_t>(Id::kCutoff), &c2, sizeof(c2), e2);
      auto ny = TISP_butterworthFilter_createCoverageNode(1U, 4U, 48000.0F, 4000.0F, 0U, 0U, form, 0.0F, e1);
      memcpy(coverageState[1], coverageState[0], sizeof(coverageState[1])); // construction clears the state
      nx->exec();
      ny->exec();
      bool stateNonZero = false;
      for (size_t i = 0; i < kCoverageStateRows * kCoverageCh; i++) {
         stateNonZero = stateNonZero || (coverageState[0][i] != 0.0F);
      }
      TISP_butterworthFilter_addCoverage((form == kHp) ? "high precision: state preserved across a cutoff update"
                                                       : "DF1: state preserved across a cutoff update",
                                         stateNonZero && TISP_butterworthFilter_coverageOutputsEqual(), testNum, fail);
   }

   // bypass copies input to output; switching it on clears the state, so switching it off restarts cold
   for (const uint32_t form : {kDf2, kHp}) {
      TISP::ErrorCtxt e0, e1;
      auto            n = TISP_butterworthFilter_createCoverageNode(0U, 4U, 48000.0F, 1000.0F, 0U, 1U, form, 10.0F, e0);
      auto nr           = TISP_butterworthFilter_createCoverageNode(1U, 4U, 48000.0F, 1000.0F, 0U, 0U, form, 10.0F, e1);
      n->exec();
      const bool same = (memcmp(coverageIn, coverageOut[0], sizeof(coverageOut[0])) == 0);

      uint32_t        off = 0U;
      uint32_t        on  = 1U;
      TISP::ErrorCtxt e2, e3, e4;
      n->setParams(static_cast<uint16_t>(Id::kBypass), &off, sizeof(off), e2);
      n->exec(); // filtered, the state is no longer zero
      n->setParams(static_cast<uint16_t>(Id::kBypass), &on, sizeof(on), e3);
      bool stateZero = true;
      for (size_t i = 0; i < kCoverageStateRows * kCoverageCh; i++) {
         stateZero = stateZero && (coverageState[0][i] == 0.0F);
      }
      n->setParams(static_cast<uint16_t>(Id::kBypass), &off, sizeof(off), e4);
      n->exec(); // cold state again, so equal to the first filtered block of a fresh node
      nr->exec();
      TISP_butterworthFilter_addCoverage((form == kHp) ? "high precision: bypass copies, switching it on clears the "
                                                         "state"
                                                       : "bypass copies, switching it on clears the state",
                                         same && stateZero && e2.isSuccess() && e3.isSuccess() && e4.isSuccess() &&
                                             TISP_butterworthFilter_coverageOutputsEqual(),
                                         testNum, fail);
   }

   // odd order all-pass is accepted
   {
      TISP::ErrorCtxt e;
      auto            n = TISP_butterworthFilter_createCoverageNode(0U, 5U, 48000.0F, 2000.0F, 2U, 0U, kHp, 10.0F, e);
      TISP_butterworthFilter_addCoverage("odd order all-pass constructed", e.isSuccess() && n, testNum, fail);
   }

   // every form follows DF2 for every order and filter type (they compute the same transfer function in different
   // forms, so they agree to float rounding, not bit for bit)
   {
      bool close = true;
      for (const uint32_t form : {kDf1, static_cast<uint32_t>(DSPLIB_BIQUAD_TDF2), kHp}) {
         for (uint32_t order = 1U; order <= 8U; order++) {
            for (uint32_t type = 0U; type <= 2U; type++) {
               if ((type == 2U) && ((order % 2U) == 0U)) {
                  continue; // all-pass needs an odd order
               }
               TISP::ErrorCtxt e0, e1;
               auto            ns =
                   TISP_butterworthFilter_createCoverageNode(0U, order, 48000.0F, 3000.0F, type, 0U, kDf2, 0.0F, e0);
               auto nf =
                   TISP_butterworthFilter_createCoverageNode(1U, order, 48000.0F, 3000.0F, type, 0U, form, 0.0F, e1);
               if (!e0.isSuccess() || !e1.isSuccess() || !ns || !nf) {
                  close = false;
                  continue;
               }
               ns->exec();
               nf->exec();
               for (size_t i = 0; i < kCoverageRows * kCoverageCh; i++) {
                  close = close && std::isfinite(coverageOut[1][i]) &&
                          (std::fabs(coverageOut[0][i] - coverageOut[1][i]) < 1.0e-3F);
               }
            }
         }
      }
      TISP_butterworthFilter_addCoverage("DF1, TDF2 and high precision track DF2, orders 1-8", close, testNum, fail);
   }

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   /* if (TI_cache_init()) { */
   /*    TI_memError("TISP_butterworthFilter"); */
   /*    return 1; */
   /* } */
   /* else */
#else
   printf("_HOST_BUILD is defined.\n");
#endif
   {
      int fail = TISP_butterworthFilter_d(&pProfile[0], 0);
      fail |= TISP_butterworthFilter_coverage();
      return fail;
   }
}

#ifdef __cplusplus
extern "C" {
#endif
/* Main call for individual test projects */
#if !defined(__ONESHOTTEST) && !defined(RTL_TEST)
int tisp_main()
{
   int fail = 1;

   uint32_t profile[1024 * 3]; // up to 1024 test supported

   fail = test_main(&profile[0]);

#if !defined(NO_PRINTF)
   int i;
   for (i = 0; i < numRuns; i++) {
      printf("Test %4d: Cold Cycles = %8d, Warm Cycles = %8d, Warm Cycles WRB = %8d\n", i, profile[3 * i],
             profile[3 * i + 1], profile[3 * i + 2]);
   }
#endif

   if (fail == 0) {
      printf("Test Pass!\n");
   }
   else {
      printf("Test Fail!\n");
   }

   return fail;
}
#endif
#ifdef __cplusplus
}
#endif
