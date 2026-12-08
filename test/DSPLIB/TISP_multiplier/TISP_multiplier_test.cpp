// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

/*include DSPLIB*/
#include <dsplib.h>

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"

#include <TISP_ErrorCtxt.hpp>
#include <tisp.hpp>

/*include test data for this kernel*/
#include "TISP_multiplier_cn.h"
#include "TISP_multiplier_idat.h"
#include "common/DSPLIB_bufParams.h"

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

int16_t volatile volatileSum = 0; /* use volatile to keep compiler from removing this operation*/

#define TISP_ROW_STRIDE(x, y) ((((x) + (y)) / (y)) * (y))

static std::unique_ptr<TISP::VirtualOp> TISP_multiplier_createKernelObject(uint32_t                               dataType,
                                                                           const TISP::TISP_BufDescList            *pInputs,
                                                                           const TISP::TISP_BufDescList            *pOutputs,
                                                                           const TISP::DSPLIB::MultiplierConfig *pConfig,
                                                                           TISP::ErrorCtxt                          &errorCtx)
{
   if (dataType == DSPLIB_FLOAT32) {
      return std::make_unique<TISP::DSPLIB::Multiplier<float>>(pInputs, pOutputs, pConfig, "Multiplier", 0,
                                                               errorCtx);
   }
   else if (dataType == DSPLIB_FLOAT64) {
      return std::make_unique<TISP::DSPLIB::Multiplier<double>>(pInputs, pOutputs, pConfig, "Multiplier", 0,
                                                                errorCtx);
   }
   errorCtx.setInvalidParameterError("TISP_multiplier_createKernelObject", "unsupported data type for Multiplier");
   return nullptr;
}

int TISP_multiplier_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;

   TISP_multiplier_testParams_t *prm;
   TISP_multiplier_testParams_t  currPrm;
   TISP_multiplier_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_multiplier");

   /* file IO for benchmarking */
   FILE *fpOutputCSV = fopen("TISP_multiplier.csv", "w+");
   fprintf(fpOutputCSV, "Test ID, Bit Width, isInterleave, oneChannelOutput, inSamples, numInputs, outChannels, "
                        "EVM cycles, Pass/Fail\n");

   /*creates custom heap object*/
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

         currentTestFail = 0;

         const size_t   elemSize     = DSPLIB_sizeof(currPrm.dataType);
         const size_t   numInputs    = currPrm.numInputs;
         const uint8_t  isInterleave = currPrm.isInterleave;
         const size_t   vl           = __C7X_VEC_SIZE_BYTES__ / elemSize;
         const uint32_t rowPadding   = currPrm.rowPadding;

         /* Interleaved: dim_x = channels, dim_y = samples. Planar: dim_x = samples, dim_y = channels.
          * The stride is the packed row size plus rowPadding elements. */
         TISP::TISP_BufDesc2D descIn[TISP::kMaxSrcAddr];
         const TISP::Types    nodeType = (currPrm.dataType == DSPLIB_FLOAT64) ? TISP::Types::kFloat64 : TISP::Types::kFloat32;
         size_t         inStrideElements[TISP::kMaxSrcAddr];
         uint8_t       *pIn[TISP::kMaxSrcAddr] = {};
         size_t         inBytes[TISP::kMaxSrcAddr];
         bool           allocOk = (numInputs >= 1) && (numInputs <= static_cast<size_t>(TISP::kMaxSrcAddr));

         for (size_t i = 0; allocOk && (i < numInputs); i++) {
            descIn[i].dataType     = nodeType;
            descIn[i].isInterleave = isInterleave;
            descIn[i].width        = isInterleave ? currPrm.inChannels[i] : currPrm.inSamples;
            descIn[i].height       = isInterleave ? currPrm.inSamples : currPrm.inChannels[i];
            descIn[i].pitchBytes   = (descIn[i].width + rowPadding) * elemSize;
            inStrideElements[i]    = descIn[i].pitchBytes / elemSize;

            /* The interleaved collapse reads whole tiles of VL rows: size every input to the padded row count */
            inBytes[i] = TISP_ROW_STRIDE(descIn[i].height, vl) * descIn[i].pitchBytes;
            auto p     = myL2Heap.allocate64ByteAligned<uint8_t>(inBytes[i]);
            pIn[i]     = p.release();
            allocOk    = allocOk && (pIn[i] != nullptr);
            if (pIn[i] != nullptr) {
               memset(pIn[i], 0, inBytes[i]);
            }
            descIn[i].pBuf = pIn[i];
         }

         const size_t widthOut  = isInterleave ? currPrm.outChannels : currPrm.inSamples;
         const size_t heightOut = isInterleave ? currPrm.inSamples : currPrm.outChannels;
         const size_t strideOut = (widthOut + rowPadding) * elemSize;
         const size_t outBytes  = TISP_ROW_STRIDE(heightOut, vl) * strideOut;

         auto  pOutHeap = myL2Heap.allocate64ByteAligned<uint8_t>(outBytes);
         void *pOut     = pOutHeap.get();
         void *pOutCn   = (void *) ddrBuffer;

         /* Only run the test if the buffer allocations fit in the heap */
         if (allocOk && pOut && (outBytes <= sizeof(ddrBuffer))) {
            memset(pOut, 0, outBytes);
            memset(pOutCn, 0, outBytes);

            for (size_t i = 0; i < numInputs; i++) {
               TI_fillBuffer_float(currPrm.testPattern, 0, pIn[i], currPrm.staticIn[i], descIn[i].width,
                                   descIn[i].height, descIn[i].pitchBytes, elemSize, testPatternString);

               /* Poison the rows between the last valid row and the padded end of each input. A stream that really
                * reads these rows would put 0x5A5A5A5A into the lanes it does not store. */
               size_t validBytes = descIn[i].height * descIn[i].pitchBytes;
               if (inBytes[i] > validBytes) {
                  memset(pIn[i] + validBytes, 0x5A, inBytes[i] - validBytes);
               }
            }

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            const TISP::TISP_BufDesc2D outDesc = {pOut, nodeType, widthOut, heightOut, strideOut, isInterleave};
            const TISP::TISP_BufDescList inputList  = {descIn, numInputs};
            const TISP::TISP_BufDescList outputList = {&outDesc, 1U};
            TISP::DSPLIB::MultiplierConfig config;
            config.oneChannelOutput = (currPrm.oneChannelOutput != 0U);

            auto k0 = TISP_multiplier_createKernelObject(currPrm.dataType, &inputList, &outputList, &config,
                                                         errorCtx);

            TI_profile_stop();

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               return -1;
            }
            if (k0 == nullptr) {
               printf("\nError, k0 is a nullptr\n");
               return -1;
            }

            /* initialize set function parameters*/
            TISP::SetAddr_t kAddr;
            for (size_t i = 0; i < numInputs; i++) {
               kAddr.src[i] = pIn[i];
            }
            kAddr.dst[0] = pOut;
            k0->setAddr(kAddr, TISP::kAddrModeInOut);

            TI_profile_start(TI_PROFILE_KERNEL_OPT);
            k0->exec();
            TI_profile_stop();

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */
            for (k = 0; k < NUM_REPS; k++) {
               TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);
               k0->exec();
               TI_profile_stop();
            }

            /*get output to L1D*/
            int16_t outSum   = 0;
            int8_t *pOutTemp = (int8_t *) pOut; /*treat output as bytes to be data type agnostic*/
            for (k = 0; k < widthOut; k++) {
               outSum += *pOutTemp;
               pOutTemp++;
            }

            /*dummy store of outSum to insure that the compiler does not remove it.*/
            volatileSum = outSum;

            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);
            k0->exec();
            TI_profile_stop();

            /* natural C reference */
            TISP_multiplier_cn((void *const *) pIn, pOutCn, currPrm.dataType, numInputs, currPrm.inChannels,
                               inStrideElements, currPrm.inSamples, currPrm.outChannels, strideOut / elemSize,
                               currPrm.oneChannelOutput, isInterleave);

            status_nat_vs_opt = TI_compare_mem_2D_float(pOut, pOutCn, 0, (double) powf(2, -10), widthOut, heightOut,
                                                        strideOut, elemSize);
            comparisonDone    = 1;

            if (currPrm.staticOut != nullptr) {
               /* the reference output is stored packed, the kernel output uses the padded stride */
               status_ref_vs_opt = TI_compare_mem_2DDualStride_float(pOut, currPrm.staticOut, 0,
                                                                     (double) powf(2, -10), widthOut, heightOut,
                                                                     strideOut, widthOut * elemSize, elemSize);
            }
            else {
               /* Set to pass since it wasn't supposed to run. */
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
            }

            /* Set the 'fail' flag based on test vector comparison results */
            currentTestFail = ((status_nat_vs_opt == TI_TEST_KERNEL_FAIL) || (status_ref_vs_opt == TI_TEST_KERNEL_FAIL) ||
                               (comparisonDone == 0))
                                  ? 1
                                  : 0;
            fail            = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

            pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
            pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
            pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

            sprintf(desc, "%s generated input | inSamples = %d, numInputs = %d, outChannels = %d", testPatternString,
                    currPrm.inSamples, currPrm.numInputs, currPrm.outChannels);

            /*write to CSV, must happen prior to write to screen because*/
            /*TI_profile_formula_add clears values in counters*/
            fprintf(fpOutputCSV, "%d, %d, %d, %d, %d, %d, %d, %d, %d\n", testNum, (int) (elemSize * 8), isInterleave,
                    currPrm.oneChannelOutput, currPrm.inSamples, currPrm.numInputs, currPrm.outChannels,
                    pProfile[3 * tpi + 1], !currentTestFail);

            TI_profile_add_test(testNum++, currPrm.inSamples * currPrm.outChannels, archCycles, 0, currentTestFail,
                                desc);
         }
         else {
            sprintf(desc, "%s data does not fit in memory | inSamples = %d, outChannels = %d", testPatternString,
                    currPrm.inSamples, currPrm.outChannels);
            TI_profile_skip_test(desc);
            /*clear the counters between runs; normally handled by*/
            /*TI_profile_add_test*/
            TI_profile_clear_run_stats();
         } /*end of memory allocation successful?*/

         /* the heap hands out raw buffers; release them so the next test starts from an empty heap */
         myL2Heap.reset();
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();
      } /* end repetitions*/
   }    /*end idat test cases*/

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_multiplier_d(&pProfile[0], 0);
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
   return fail;
}

#ifdef __cplusplus
}
#endif
