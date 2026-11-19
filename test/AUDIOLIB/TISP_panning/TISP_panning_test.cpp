// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

// include AUDIOLIB
#include <audiolib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <tisp.hpp>

#include "TISP_node_factory.hpp"

// include test data for this kernel
#include "TISP_panning_cn.h"
#include "TISP_panning_idat.h"
#include "common/AUDIOLIB_bufParams.h"

#if SOC == j722s
#define L2SRAM_HEAP_SIZE (1024 * 1024) // 1 MB
#elif SOC == AM62A || AM62D
#define L2SRAM_HEAP_SIZE (800 * 1024) // 800 KB
#elif SOC == AM275
#define L2SRAM_HEAP_SIZE (2048 * 1024) // 2MB KB
#endif

#ifdef WIN32
#if defined(__C7504__)
int8_t l2auxBuffer[TISP_L2_BUFFER_SIZE];
int8_t ddrBuffer[2048 * 1024];
#elif defined(__C7524__)
int8_t l2auxBuffer[TISP_L2_BUFFER_SIZE];
int8_t ddrBuffer[1 * 1024 * 1024];
#else
int8_t msmcBuffer[TISP_L3_RESULTS_BUFFER_SIZE];
int8_t ddrBuffer[2048 * 1024];
#endif
#else
#if defined(__C7504__)
__attribute__((section(".l2sramaux"), aligned(64))) int8_t  l2auxBuffer[TISP_L2_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t    ddrBuffer[2048 * 1024];
__attribute__((section(".l2sramData"), aligned(64))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#elif defined(__C7524__)
__attribute__((section(".ddrData"), aligned(128))) int8_t    ddrBuffer[1 * 1024 * 1024];
__attribute__((section(".l2sramData"), aligned(128))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#else
__attribute__((section(".msmcData"), aligned(64))) int8_t msmcBuffer[TISP_L3_RESULTS_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t  ddrBuffer[2048 * 1024];
#endif
#endif // WIN32

int16_t volatile volatileSum = 0; // use volatile to keep compiler from removing this operation

template <typename T>
std::unique_ptr<TISP::VirtualOp> TISP_panning_createNode(void            *pIn,
                                                         void            *pOut,
                                                         int32_t         *channelConfig,
                                                         size_t           widthIn,
                                                         size_t           heightIn,
                                                         size_t           strideIn,
                                                         size_t           widthOut,
                                                         size_t           heightOut,
                                                         size_t           strideOut,
                                                         uint8_t          isInterleave,
                                                         int32_t          samplingRate,
                                                         float            sourceAzimuth,
                                                         float            smoothingTime,
                                                         TISP::ErrorCtxt &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, widthIn, heightIn, strideIn, isInterleave};
   const TISP::TISP_BufDesc2D outDesc = {pOut,      TISP::ElementDType<T>::value, widthOut, heightOut, strideOut,
                                         isInterleave};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   TISP::AUDIOLIB::PanningConfig config;
   config.pChannelConfig = channelConfig;
   config.samplingRate   = samplingRate;

   TISP::AUDIOLIB::PanningTunableParams<T> params;
   params.sourceAzimuth = sourceAzimuth;
   params.smoothingTime = smoothingTime;

   return std::make_unique<TISP::AUDIOLIB::Panning<T>>(&inputs, &outputs, &config, &params, "Panning", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp> TISP_panning_createKernelObject(void            *pIn,
                                                                 void            *pOut,
                                                                 int32_t         *channelConfig,
                                                                 size_t           widthIn,
                                                                 size_t           heightIn,
                                                                 size_t           strideIn,
                                                                 size_t           widthOut,
                                                                 size_t           heightOut,
                                                                 size_t           strideOut,
                                                                 uint8_t          isInterleave,
                                                                 int32_t          samplingRate,
                                                                 float            sourceAzimuth,
                                                                 float            smoothingTime,
                                                                 uint32_t         dataType,
                                                                 TISP::ErrorCtxt &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return TISP_panning_createNode<float>(pIn, pOut, channelConfig, widthIn, heightIn, strideIn, widthOut, heightOut,
                                            strideOut, isInterleave, samplingRate, sourceAzimuth, smoothingTime,
                                            errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_panning_createKernelObject", "unsupported data type for Panning kernel");
      return nullptr;
   }
}

/* True when the source moves to nextAzimuth before block n (0-based); changeFrame is 1-based, 0 means never. */
static bool TISP_panning_isChangeFrame(const TISP_panning_testParams_t &prm, size_t n)
{
   return (prm.changeFrame != 0U) && (n == (size_t) (prm.changeFrame - 1U));
}

/* Moves the node's source to nextAzimuth if the move is scheduled before block n. The running gains are kept, so
 * the node fades from where the previous block left off. Returns false if setParams failed. */
static bool TISP_panning_applyNextAzimuth(TISP::VirtualOp                 *k0,
                                          const TISP_panning_testParams_t &prm,
                                          size_t                           n,
                                          TISP::ErrorCtxt                 &errorCtx)
{
   if (TISP_panning_isChangeFrame(prm, n)) {
      float azimuth = prm.nextAzimuth;
      k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::PanningParamId::kSourceAzimuth), &azimuth, sizeof(azimuth),
                    errorCtx);
      if (!errorCtx.isSuccess()) {
         printf("\nError setting source azimuth before block %zu: %s\n", n, errorCtx.getMessage());
      }
   }
   return errorCtx.isSuccess();
}

int TISP_panning_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_panning_testParams_t *prm;
   TISP_panning_testParams_t  currPrm;
   TISP_panning_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_panning");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_panning.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "NumSamples, NumChannels, IsInterleave, SmoothingTime, Arch cycles, EVM "
                        "cycles, EVM/Arch cycles, Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

   static TISP_panning_cnState_t cnState;

   for (tpi = 0; tpi < test_cases; tpi++) {
      numReps = prm[tpi].numReps;
      testNum = prm[tpi].testID;
      currPrm = prm[tpi];

      for (repCount = 0; repCount < numReps; repCount++) {
         int32_t status_nat_vs_opt = TI_TEST_KERNEL_FAIL;
         int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;

         /* Sometimes, depending on certain compile flags, the test will be
          * marked PASS even if no comparison is done. This flag is to detect
          * if a comparison was done or not                                   */
         int32_t comparisonDone = 0;

         currentTestFail     = 0;
         size_t dataSize     = AUDIOLIB_sizeof(currPrm.dataType);
         size_t strideIn     = currPrm.strideIn;
         size_t strideOut    = currPrm.strideOut;
         size_t isInterleave = currPrm.isInterleave;
         size_t numBlocks    = currPrm.numBlocks;
         size_t numSamples   = currPrm.numSamples;
         size_t numChannels  = currPrm.numChannels;

         /* Planar: input one row of samples, output one row per channel.
          * Interleaved: input one column of samples, output one row per sample. */
         size_t widthIn   = (isInterleave == 1) ? 1 : numSamples;
         size_t heightIn  = (isInterleave == 1) ? numSamples : 1;
         size_t widthOut  = (isInterleave == 1) ? numChannels : numSamples;
         size_t heightOut = (isInterleave == 1) ? numSamples : numChannels;

         /* One block occupies heightIn (heightOut) rows; blocks are stacked back to back. */
         size_t inBlockBytes      = heightIn * strideIn;
         size_t outBlockBytes     = heightOut * strideOut;
         size_t inputSize         = numBlocks * inBlockBytes;
         size_t outputSize        = numBlocks * outBlockBytes;
         size_t strideInElements  = strideIn / dataSize;
         size_t strideOutElements = strideOut / dataSize;

         auto pIn  = myL2Heap.allocate64ByteAligned<uint8_t>(inputSize);
         auto pOut = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);

         void *pOutCn = (void *) ddrBuffer;

         /* Every block's input and output are allocated up front, so the case only runs when:
          *  - there is at least one block (block 0 is always executed as the cold run),
          *  - the input and output of all blocks fit in the L2 heap, and
          *  - the natural-C output of all blocks fits in ddrBuffer (checked before it is cleared). */
         const bool hasBlocks = (numBlocks >= 1U);
         const bool fitsL2    = (pIn.get() != nullptr) && (pOut.get() != nullptr);
         const bool fitsDdr   = (outputSize <= sizeof(ddrBuffer));

         if (hasBlocks && fitsL2 && fitsDdr) {
            memset(pOutCn, 0, outputSize);

            for (size_t n = 0; n < numBlocks; n++) {
               // fill input buffer; block n of the static input starts at n * numSamples elements
               TI_fillBuffer_float(prm[tpi].testPattern, 0, pIn.get() + n * inBlockBytes,
                                   (uint8_t *) prm[tpi].staticIn0 + n * numSamples * dataSize, widthIn, heightIn,
                                   strideIn, dataSize, testPatternString);
            }

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            auto            k0 = TISP_panning_createKernelObject(
                pIn.get(), pOut.get(), currPrm.channelConfig, widthIn, heightIn, strideIn, widthOut, heightOut,
                strideOut, static_cast<uint8_t>(isInterleave), currPrm.samplingRate, currPrm.sourceAzimuth,
                currPrm.smoothingTime, currPrm.dataType, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               TI_profile_stop();
               fclose(fpOutputCSV);
               return -1;
            }

            TI_profile_stop();

            /* The tunable params read back must be the ones the node was created with */
            TISP::AUDIOLIB::PanningTunableParams<float> readBack;
            size_t                                      readBackSize = sizeof(readBack);
            k0->getParams(static_cast<uint16_t>(TISP::AUDIOLIB::PanningParamId::kAll), &readBack, &readBackSize,
                          errorCtx);
            if (!errorCtx.isSuccess() || (readBackSize != sizeof(readBack)) ||
                (readBack.sourceAzimuth != currPrm.sourceAzimuth) || (readBack.smoothingTime != currPrm.smoothingTime)) {
               printf("\nError reading back panning params: %s\n", errorCtx.getMessage());
               currentTestFail = 1;
            }

            /* The node carries its running gains across exec calls, so every block is executed exactly once and in
             * order: block 0 cold, blocks 1 .. numBlocks - 2 warm, and the last block warm with write-back. Before
             * each block, the source is moved to nextAzimuth if the move is scheduled there. */

            // initialize set function parameters
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode;

            // set address for block to process
            kAddrMode    = TISP::kAddrModeInOut;
            kAddr.src[0] = (uint8_t *) pIn.get();
            kAddr.dst[0] = (uint8_t *) pOut.get();

            k0->setAddr(kAddr, kAddrMode);

            if (!TISP_panning_applyNextAzimuth(k0.get(), currPrm, 0, errorCtx)) {
               currentTestFail = 1;
            }

            TI_profile_start(TI_PROFILE_KERNEL_OPT);

            // Execute the kernel
            k0->exec();

            TI_profile_stop();

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */
            for (size_t n = 1; (n + 1) < numBlocks; n++) {

               // set address for block to process
               kAddrMode    = TISP::kAddrModeInOut;
               kAddr.src[0] = (uint8_t *) pIn.get() + n * inBlockBytes;
               kAddr.dst[0] = (uint8_t *) pOut.get() + n * outBlockBytes;

               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               k0->setAddr(kAddr, kAddrMode);

               if (!TISP_panning_applyNextAzimuth(k0.get(), currPrm, n, errorCtx)) {
                  currentTestFail = 1;
               }

               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            /* Block 0 has already run; with a single block there is nothing left for the write-back pass, and
             * running block 0 again would advance the running gains a second time. */
            if (numBlocks > 1) {
               // set address for block to process
               kAddrMode    = TISP::kAddrModeInOut;
               kAddr.src[0] = (uint8_t *) pIn.get() + (numBlocks - 1) * inBlockBytes;
               kAddr.dst[0] = (uint8_t *) pOut.get() + (numBlocks - 1) * outBlockBytes;
               k0->setAddr(kAddr, kAddrMode);

               if (!TISP_panning_applyNextAzimuth(k0.get(), currPrm, numBlocks - 1, errorCtx)) {
                  currentTestFail = 1;
               }

               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            // get output to L1D
            int16_t outSum   = 0;
            int8_t *pOutTemp = (int8_t *) pOut.get(); // treat output as bytes to be data type agnostic
            for (k = 0; k < outputSize; k++) {
               outSum += *pOutTemp;
               pOutTemp++;
            }

            // dummy store of outSum to insure that the compiler does not remove it.
            volatileSum = outSum;

            /* Natural-C reference: same layout, same source move, run over all blocks in order */
            if (TISP_panning_cn_init(&cnState, currPrm.channelConfig, (uint32_t) numChannels) != 0) {
               printf("\nUnsupported layout for the natural-C reference\n");
               currentTestFail = 1;
            }
            else {
               TISP_panning_cn_set(&cnState, currPrm.sourceAzimuth, currPrm.smoothingTime, currPrm.samplingRate);

               for (size_t n = 0; n < numBlocks; n++) {
                  if (TISP_panning_isChangeFrame(currPrm, n)) {
                     TISP_panning_cn_set(&cnState, currPrm.nextAzimuth, currPrm.smoothingTime, currPrm.samplingRate);
                  }
                  TISP_panning_cn_exec(&cnState, (const float *) ((uint8_t *) pIn.get() + n * inBlockBytes),
                                       (float *) ((uint8_t *) pOutCn + n * outBlockBytes), numSamples,
                                       strideInElements, strideOutElements, (uint32_t) isInterleave);
               }
            }

            status_nat_vs_opt = TI_TEST_KERNEL_PASS;
            for (size_t n = 0; n < numBlocks; n++) {
               status_nat_vs_opt &= TI_compare_mem_2D_float((void *) (pOut.get() + n * outBlockBytes),
                                                            (void *) ((uint8_t *) pOutCn + n * outBlockBytes), 0.001,
                                                            (double) powf(2, -10), widthOut, heightOut, strideOut,
                                                            dataSize);
            }

            comparisonDone = 1;
            if (currPrm.staticOut != nullptr) {
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               for (size_t n = 0; n < numBlocks; n++) {
                  status_ref_vs_opt &= TI_compare_mem_2DDualStride_float(
                      (void *) (pOut.get() + n * outBlockBytes),
                      (void *) ((uint8_t *) currPrm.staticOut + n * widthOut * heightOut * dataSize), 0.001,
                      (double) powf(2, -10), widthOut, heightOut, strideOut, widthOut * dataSize, dataSize);
               }
            }
            else {
               /* Set to pass since it wasn't supposed to run. */
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
            }
            /* Set the 'fail' flag based on test vector comparison results */

            currentTestFail =
                ((status_nat_vs_opt == TI_TEST_KERNEL_FAIL) || (status_ref_vs_opt == TI_TEST_KERNEL_FAIL) ||
                 (comparisonDone == 0) || (currentTestFail == 1))
                    ? 1
                    : 0;

            fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

            pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
            pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
            pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

            sprintf(desc, "%s generated input | Data size=%d | numChannels=%u, isInterleave=%u, smoothingTime=%.2f",
                    testPatternString, AUDIOLIB_sizeof(currPrm.dataType), currPrm.numChannels, currPrm.isInterleave,
                    currPrm.smoothingTime);

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_panning, %d, %d,  "
                    "%d, %d, %d, %.2f, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.numSamples, currPrm.numChannels, currPrm.isInterleave,
                    currPrm.smoothingTime, archCycles, pProfile[3 * tpi + 1],
                    ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles), !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.numSamples * currPrm.numChannels, 0, 0, currentTestFail, desc);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            const char *reason = !hasBlocks ? "numBlocks must be at least 1"
                                 : !fitsL2  ? "input + output of all blocks do not fit in the L2 heap"
                                            : "natural-C output of all blocks does not fit in ddrBuffer";
            printf("\nTest %u skipped: %s (numBlocks=%u, input=%zu B, output=%zu B)\n", testNum, reason,
                   currPrm.numBlocks, inputSize, outputSize);

            /* Nothing was profiled: report 0 cycles instead of leaving the slots uninitialized */
            pProfile[3 * tpi]     = 0;
            pProfile[3 * tpi + 1] = 0;
            pProfile[3 * tpi + 2] = 0;

            sprintf(desc, "Data size=%d, numSamples=%d, numChannels=%d, numBlocks=%d", AUDIOLIB_sizeof(currPrm.dataType),
                    currPrm.numSamples, currPrm.numChannels, currPrm.numBlocks);
            TI_profile_skip_test(desc);
            // clear the counters between runs; normally handled by
            // TI_profile_add_test
            TI_profile_clear_run_stats();
         } // end of memory allocation successful?
      } // end repetitions
   } // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   (void) estCycles;
   (void) LevelOfFeedback;

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_panning_d(&pProfile[0], 0);
}

/* Main call for individual test projects */
#ifdef __cplusplus
extern "C" {
#endif
int test_main_d()
{
   int fail = 1;

   uint32_t profile[256 * 3];

   /* TISP_TEST_init(); */

   fail = test_main(&profile[0]);

#if !defined(NO_PRINTF)
   if (fail == 0)
      printf("Test Pass!\n");
   else
      printf("Test Fail!\n");

   int i;
   for (i = 0; i < test_cases; i++) {
      printf("Test %4d: Cold Cycles = %8d, Warm Cycles = %8d, Warm Cycles WRB = "
             "%8d\n",
             i, profile[3 * i], profile[3 * i + 1], profile[3 * i + 2]);
   }
#endif
   return 0;
}

#ifdef __cplusplus
}
#endif
