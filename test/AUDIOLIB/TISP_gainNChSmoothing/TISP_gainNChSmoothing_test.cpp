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
#include "TISP_gainNChSmoothing_cn.h"
#include "TISP_gainNChSmoothing_idat.h"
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

float    *currentGain, *targetGain, *gainStep, smoothingCoefficient;
int32_t  *remainingFadeSamples;
uint32_t  maxRemainingFadeSamples, currentFadeType;
float    *getCurrentGain() { return currentGain; }
float    *getTargetGain() { return targetGain; }
float    *getGainStep() { return gainStep; }
int32_t  *getRemainingFadeSamples() { return remainingFadeSamples; }
uint32_t *getMaxRemainingFadeSamples() { return &maxRemainingFadeSamples; }
float    *getSmoothingCoefficient() { return &smoothingCoefficient; }
uint32_t *getFadeType() { return &currentFadeType; }

template <typename T>
std::unique_ptr<TISP::VirtualOp> TISP_gainNChSmoothing_createNode(void            *pIn,
                                                                  void            *pGain,
                                                                  void            *pOut,
                                                                  size_t           widthIn,
                                                                  size_t           heightIn,
                                                                  size_t           strideIn,
                                                                  size_t           strideOut,
                                                                  uint8_t          isInterleave,
                                                                  float            samplingRate,
                                                                  float            fadeTime,
                                                                  uint32_t         fadeType,
                                                                  uint32_t         gainUnit,
                                                                  TISP::ErrorCtxt &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, widthIn, heightIn, strideIn, isInterleave};
   const TISP::TISP_BufDesc2D outDesc = {pOut,        TISP::ElementDType<T>::value, widthIn, heightIn, strideOut,
                                         isInterleave};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   TISP::AUDIOLIB::GainNChSmoothingConfig config;
   config.samplingRate = samplingRate;
   config.gainUnit     = gainUnit;

   // The node fades to the gains in pGain
   TISP::AUDIOLIB::GainNChSmoothingTunableParams<T> defaultParams;
   defaultParams.pGains   = static_cast<float *>(pGain);
   defaultParams.fadeTime = fadeTime;
   defaultParams.fadeType = fadeType;

   return std::make_unique<TISP::AUDIOLIB::GainNChSmoothing<T>>(&inputs, &outputs, &config, &defaultParams,
                                                                "GainNChSmoothing", 0, errorCtx);
}

std::unique_ptr<TISP::VirtualOp> TISP_gainNChSmoothing_createKernelObject(void            *pIn,
                                                                          void            *pGain,
                                                                          void            *pOut,
                                                                          size_t           widthIn,
                                                                          size_t           heightIn,
                                                                          size_t           strideIn,
                                                                          size_t           strideOut,
                                                                          uint8_t          isInterleave,
                                                                          float            samplingRate,
                                                                          float            fadeTime,
                                                                          uint32_t         fadeType,
                                                                          uint32_t         gainUnit,
                                                                          uint32_t         dataType,
                                                                          TISP::ErrorCtxt &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return TISP_gainNChSmoothing_createNode<float>(pIn, pGain, pOut, widthIn, heightIn, strideIn, strideOut,
                                                     isInterleave, samplingRate, fadeTime, fadeType, gainUnit, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_gainNChSmoothing_createKernelObject",
                                        "unsupported data type for GainNChSmoothing kernel");
      return nullptr;
   }
}

int TISP_gainNChSmoothing_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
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

   TISP_gainNChSmoothing_testParams_t *prm;
   TISP_gainNChSmoothing_testParams_t  currPrm;
   TISP_gainNChSmoothing_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_gainNChSmoothing");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_gainNChSmoothing.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, Test type, "
                        "WidthIn, HeightIn, Arch cycles, EVM "
                        "cycles, EVM/Arch cycles, Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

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

         currentTestFail       = 0;
         size_t   dataSize     = AUDIOLIB_sizeof(currPrm.dataType);
         size_t   strideIn     = currPrm.strideInElements;
         size_t   strideOut    = currPrm.strideOutElements;
         size_t   isInterleave = currPrm.isInterleave;
         size_t   numBlocks    = currPrm.numBlocks;
         size_t   widthIn      = currPrm.widthIn;
         size_t   heightIn     = currPrm.heightIn;
         size_t   numChannels  = currPrm.heightIn;
         uint32_t bypassMode   = currPrm.bypassMode;
         float    samplingRate = currPrm.samplingRate;
         float    fadeTime     = currPrm.fadeTime;
         uint32_t fadeType     = currPrm.fadeType;
         uint32_t gainUnit     = currPrm.gainUnit;
         size_t   updateBlock  = currPrm.updateBlock;
         float   *pStaticGains = (float *) currPrm.staticIn1;
         float   *pTargetGains = &pStaticGains[numChannels];
         float   *pUpdateGains = &pStaticGains[2U * numChannels];
         currentGain           = (float *) malloc(numChannels * sizeof(float));
         targetGain            = (float *) malloc(numChannels * sizeof(float));
         gainStep              = (float *) malloc(numChannels * sizeof(float));
         remainingFadeSamples  = (int32_t *) malloc(numChannels * sizeof(int32_t));
         // Same starting gain as the kernel's init
         for (size_t ch = 0; ch < numChannels; ch++) {
            currentGain[ch] = 1.0f;
            targetGain[ch]  = 1.0f;
            gainStep[ch]    = 1.0f;
         }
         memset(remainingFadeSamples, 0, numChannels * sizeof(int32_t));
         if (isInterleave == 1) {
            widthIn  = currPrm.heightIn;
            heightIn = currPrm.widthIn;
         }
         else {
            widthIn  = currPrm.widthIn;
            heightIn = currPrm.heightIn;
         }
         size_t inputSize         = numBlocks * heightIn * strideIn;
         size_t gainsSize         = numChannels * dataSize;
         size_t outputSize        = numBlocks * heightIn * strideOut;
         size_t strideInElements  = strideIn / dataSize;
         size_t strideOutElements = strideOut / dataSize;

         // The update at updateBlock retargets the running fade, possibly with a new fade time and type
         TISP::AUDIOLIB::GainNChSmoothingTunableParams<float> updateParams;
         updateParams.bypassMode = bypassMode;
         updateParams.pGains     = pUpdateGains;
         updateParams.fadeTime   = currPrm.updateFadeTime;
         updateParams.fadeType   = currPrm.updateFadeType;

         auto pIn    = myL2Heap.allocate64ByteAligned<uint8_t>(inputSize);
         auto pGains = myL2Heap.allocate64ByteAligned<uint8_t>(gainsSize);
         auto pOut   = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);

         void *pOutCn = (void *) ddrBuffer;
         memset(pOutCn, 0, outputSize);

         /* Only run the test if the buffer allocations fit in the heap */
         if (pIn.get() && pGains.get() && pOut.get() && pOutCn) {
            for (size_t n = 0; n < numBlocks; n++) {
               if (currPrm.dataType == AUDIOLIB_FLOAT32 || currPrm.dataType == AUDIOLIB_FLOAT64) {
                  // fill input buffer
                  TI_fillBuffer_float(prm[tpi].testPattern, 0, pIn.get() + n * heightIn * strideIn,
                                      prm[tpi].staticIn0 + n * heightIn * widthIn * dataSize, widthIn, heightIn,
                                      strideIn, dataSize, testPatternString);
               }
            }

            // The node's caller-owned gain array starts with the initial gains
            TI_fillBuffer_float(prm[tpi].testPattern, 0, pGains.get(), pStaticGains, numChannels, 1, 0, dataSize,
                                testPatternString);

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            auto            k0 = TISP_gainNChSmoothing_createKernelObject(
                           pIn.get(), pGains.get(), pOut.get(), widthIn, heightIn, strideIn, strideOut,
                           static_cast<uint8_t>(isInterleave), samplingRate, fadeTime, fadeType, gainUnit, currPrm.dataType,
                           errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               return -1;
            }

            // The target gains retarget the startup fade
            k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::GainNChSmoothingParamId::kGains), pTargetGains,
                          gainsSize, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError setting gains: %s\n", errorCtx.getMessage());
               return -1;
            }

            k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::GainNChSmoothingParamId::kBypass), &bypassMode,
                          sizeof(bypassMode), errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError setting bypass mode: %s\n", errorCtx.getMessage());
               return -1;
            }

            TI_profile_stop();

            // initialize set function parameters
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode;

            // set address for block to process
            kAddrMode    = TISP::kAddrModeInOut;
            kAddr.src[0] = (uint8_t *) pIn.get();
            kAddr.dst[0] = (uint8_t *) pOut.get();

            k0->setAddr(kAddr, kAddrMode);

            TI_profile_start(TI_PROFILE_KERNEL_OPT);

            // Execute the kernel
            k0->exec();

            TI_profile_stop();

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */

            for (size_t n = 1; (n + 1) < numBlocks; n++) {

               if (n == updateBlock) {
                  k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::GainNChSmoothingParamId::kAll), &updateParams,
                                sizeof(updateParams), errorCtx);
                  if (!errorCtx.isSuccess()) {
                     printf("\nError updating params: %s\n", errorCtx.getMessage());
                     return -1;
                  }
               }

               // set address for block to process
               kAddrMode    = TISP::kAddrModeInOut;
               kAddr.src[0] = (uint8_t *) pIn.get() + n * heightIn * strideIn;
               kAddr.dst[0] = (uint8_t *) pOut.get() + n * heightIn * strideOut;

               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

               k0->setAddr(kAddr, kAddrMode);

               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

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

            if (numBlocks != 1) {
               if ((numBlocks - 1) == updateBlock) {
                  k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::GainNChSmoothingParamId::kAll), &updateParams,
                                sizeof(updateParams), errorCtx);
                  if (!errorCtx.isSuccess()) {
                     printf("\nError updating params: %s\n", errorCtx.getMessage());
                     return -1;
                  }
               }

               // set address for block to process
               kAddrMode    = TISP::kAddrModeInOut;
               kAddr.src[0] = (uint8_t *) pIn.get() + (numBlocks - 1) * heightIn * strideIn;
               kAddr.dst[0] = (uint8_t *) pOut.get() + (numBlocks - 1) * heightIn * strideOut;
               k0->setAddr(kAddr, kAddrMode);

               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            outputSize = widthIn;

            // The natural C reference takes linear gains only: convert the gains in gainUnit as the node does
            float *pLinearGains = (float *) malloc(3U * numChannels * sizeof(float));
            for (size_t i = 0; i < (3U * numChannels); i++) {
               pLinearGains[i] = (gainUnit != 0U) ? powf(10.0f, pStaticGains[i] / 20.0f) : pStaticGains[i];
            }
            AUDIOLIB_gainNChSmoothing_cn_set(pLinearGains, fadeTime, fadeType, samplingRate, numChannels);
            AUDIOLIB_gainNChSmoothing_cn_set(&pLinearGains[numChannels], fadeTime, fadeType, samplingRate,
                                             numChannels);
            for (size_t n = 0; n < numBlocks; n++) {
               if ((updateBlock != 0U) && (n == updateBlock)) {
                  AUDIOLIB_gainNChSmoothing_cn_set(&pLinearGains[2U * numChannels], currPrm.updateFadeTime,
                                                   currPrm.updateFadeType, samplingRate, numChannels);
               }
               if (bypassMode != 0U) {
                  // bypass copies the input to the output, leaving the gain unapplied
                  uint8_t *pSrcCn = (uint8_t *) pIn.get() + n * heightIn * strideIn;
                  uint8_t *pDstCn = (uint8_t *) pOutCn + n * heightIn * strideOut;
                  for (size_t i = 0; i < heightIn; i++) {
                     memcpy(&pDstCn[i * strideOut], &pSrcCn[i * strideIn], widthIn * dataSize);
                  }
               }
               else {
                  AUDIOLIB_gainNChSmoothing_cn(pIn.get() + n * heightIn * strideIn, pOutCn + n * heightIn * strideOut,
                                               currPrm.dataType, widthIn, heightIn, strideInElements, strideOutElements,
                                               isInterleave);
               }
            }

            free(pLinearGains);

            status_nat_vs_opt = TI_TEST_KERNEL_PASS;
            for (size_t n = 0; n < numBlocks; n++) {
               status_nat_vs_opt &= TI_compare_mem_2D_float(
                   (void *) pOut.get() + n * heightIn * strideOut, (void *) pOutCn + n * heightIn * strideOut, 0.001,
                   (double) powf(2, -10), widthIn, heightIn, strideOut, dataSize);
            }

            comparisonDone = 1;
            if (currPrm.staticOut != nullptr) {
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               for (size_t n = 0; n < numBlocks; n++) {
                  if (currPrm.dataType == AUDIOLIB_FLOAT32 || currPrm.dataType == AUDIOLIB_FLOAT64) {
                     status_ref_vs_opt &= TI_compare_mem_2DDualStride_float(
                         (void *) pOut.get() + n * heightIn * strideOut,
                         (void *) currPrm.staticOut + n * widthIn * heightIn * dataSize, 0.001, (double) powf(2, -10),
                         widthIn, heightIn, strideOut, widthIn * dataSize, dataSize);
                  }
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

            sprintf(desc, "%s generated input | Data size=%d ", testPatternString, AUDIOLIB_sizeof(currPrm.dataType));

            // write to CSV, must happen prior to write to screen because
            // TI_profile_formula_add clears values in counters
            fprintf(fpOutputCSV,
                    "TISP_gainNChSmoothing, %d, %d,  "
                    "%d, %d, %lu, %d, %.2f, %d\n",
                    testNum, currPrm.testPattern, currPrm.widthIn, currPrm.heightIn, archCycles, pProfile[3 * tpi + 1],
                    ((float) cycles[TI_PROFILE_KERNEL_OPT]) / ((float) archCycles), !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.widthIn * currPrm.heightIn, 0, 0, currentTestFail, desc);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
         }
         else {
            sprintf(desc, "Data size=%d, widthIn size=%d, heightIn size=%d", AUDIOLIB_sizeof(currPrm.dataType),
                    currPrm.widthIn, currPrm.heightIn);
            TI_profile_skip_test(desc);
            // clear the counters between runs; normally handled by
            // TI_profile_add_test
            TI_profile_clear_run_stats();
         } // end of memory allocation successful?

         // release the reference state of this test case
         free(currentGain);
         free(targetGain);
         free(gainStep);
         free(remainingFadeSamples);
      } // end repetitions
   }    // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_gainNChSmoothing_d(&pProfile[0], 0);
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
