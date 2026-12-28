// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_overwriteControl_superNode_idat.h"
#include "TISP_test.h"
#include <TISP_ErrorCtxt.hpp>
#include <audiolib.h>
#include <tisp.hpp>

#include "../../../src/superNode/TISP_dmaUtils.hpp"
#include "TISP_superNode.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include "drivers/sciclient/include/tisci/lpm/tisci_lpm.h"
#include <TISP_overwriteControl.hpp>
#include <cstring>
#include <kernel/dpl/CacheP.h>

#if SOC == j722s
#define L2SRAM_HEAP_SIZE (1024 * 1024) // 1 MB
#elif SOC == AM62A || AM62D
#define L2SRAM_HEAP_SIZE (800 * 1024) // 800 KB
#elif SOC == AM275
#define L2SRAM_HEAP_SIZE (2048 * 1024) // 2MB KB
#endif

#define TOTAL_DMA_CHANNELS (2)

#ifdef WIN32
#if defined(__C7504__)
int8_t l2auxBuffer[TISP_L2_BUFFER_SIZE];
int8_t ddrBuffer[32 * 1024 * 1024];
#elif defined(__C7524__)
int8_t l2auxBuffer[TISP_L2_BUFFER_SIZE];
int8_t ddrBuffer[1 * 1024 * 1024];
#else
int8_t msmcBuffer[TISP_L3_RESULTS_BUFFER_SIZE];
int8_t ddrBuffer[32 * 1024 * 1024];
#endif
#else
#if defined(__C7504__)
__attribute__((section(".l2sramaux"), aligned(64))) int8_t  l2auxBuffer[TISP_L2_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t    ddrBuffer[32 * 1024 * 1024];
__attribute__((section(".l2sramData"), aligned(64))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#elif defined(__C7524__)
__attribute__((section(".ddrData"), aligned(128))) int8_t    ddrBuffer[1 * 1024 * 1024];
__attribute__((section(".l2sramData"), aligned(128))) int8_t l2SramHeap[L2SRAM_HEAP_SIZE];
#else
__attribute__((section(".msmcData"), aligned(64))) int8_t msmcBuffer[TISP_L3_RESULTS_BUFFER_SIZE];
__attribute__((section(".ddrData"), aligned(64))) int8_t  ddrBuffer[32 * 1024 * 1024];
#endif
#endif // WIN32

int16_t volatile volatileSum = 0; // use volatile to keep compiler from removing this operation

void TISP_overwriteControl_deleteSuperNode(TISP::SuperNode::superNodeVec *mySuperNodeVec)
{
   delete (mySuperNodeVec);
   return;
}

template <typename T>
static TISP::SuperNode::superNodeVec *TISP_overwriteControl_createTyped(void            *pIn,
                                                                        void            *pOut,
                                                                        void            *pInputBlock0,
                                                                        int32_t         *pOverwrite,
                                                                        float           *pValue,
                                                                        int32_t          widthIn,
                                                                        int32_t          heightIn,
                                                                        int32_t          outPitch,
                                                                        int32_t          blockWidth,
                                                                        int32_t          blockHeight,
                                                                        void            *pOutputBlock,
                                                                        uint32_t         isInterleave,
                                                                        TISP::ErrorCtxt &errorCtx)
{
   const size_t               blockPitch = static_cast<size_t>(blockWidth) * sizeof(T);
   const TISP::TISP_BufDesc2D inDesc     = {pInputBlock0,
                                            TISP::ElementDType<T>::value,
                                            static_cast<size_t>(blockWidth),
                                            static_cast<size_t>(blockHeight),
                                            blockPitch,
                                            static_cast<uint8_t>(isInterleave)};
   const TISP::TISP_BufDesc2D outDesc    = {pOutputBlock,
                                            TISP::ElementDType<T>::value,
                                            static_cast<size_t>(blockWidth),
                                            static_cast<size_t>(blockHeight),
                                            blockPitch,
                                            static_cast<uint8_t>(isInterleave)};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   TISP::AUDIOLIB::OverwriteControlTunableParams<T> defaultParams;
   defaultParams.pOverwrite = pOverwrite;
   defaultParams.pValue     = pValue;

   auto k0 = std::make_unique<TISP::AUDIOLIB::OverwriteControl<T>>(&inputs, &outputs, &defaultParams,
                                                                   "OverwriteControl", 0, errorCtx);

   if (!errorCtx.isSuccess()) {
      printf("\nError creating OverwriteControl node: %s\n", errorCtx.getMessage());
      return nullptr;
   }

   auto myOpVec0 = std::make_unique<TISP::opVec>();

   myOpVec0->push_back(std::move(k0));
   auto mySuperNodeVec = new TISP::SuperNode::superNodeVec();

   auto s0 = std::make_unique<TISP::SuperNode::I2dToO2d<T, T>>(
       std::move(myOpVec0), (T *) pIn, (T *) pOut, (T *) pInputBlock0, (T *) pOutputBlock, widthIn, heightIn,
       blockWidth, blockHeight, widthIn * sizeof(T), outPitch, TOTAL_DMA_CHANNELS);
   mySuperNodeVec->push_back(std::move(s0));

   return mySuperNodeVec;
}

TISP::SuperNode::superNodeVec *TISP_overwriteControl_createSuperNode(void            *pIn,
                                                                     void            *pOut,
                                                                     void            *pInputBlock0,
                                                                     int32_t         *pOverwrite,
                                                                     float           *pValue,
                                                                     void            *pOutputBlock,
                                                                     int32_t          widthIn,
                                                                     int32_t          heightIn,
                                                                     int32_t          outPitch,
                                                                     int32_t          blockWidth,
                                                                     int32_t          blockHeight,
                                                                     uint32_t         dataType,
                                                                     uint32_t         isInterleave,
                                                                     TISP::ErrorCtxt &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return TISP_overwriteControl_createTyped<float>(pIn, pOut, pInputBlock0, pOverwrite, pValue, widthIn, heightIn,
                                                      outPitch, blockWidth, blockHeight, pOutputBlock, isInterleave,
                                                      errorCtx);
   }
   else if (dataType == AUDIOLIB_INT32) {
      return TISP_overwriteControl_createTyped<int32_t>(pIn, pOut, pInputBlock0, pOverwrite, pValue, widthIn,
                                                        heightIn, outPitch, blockWidth, blockHeight, pOutputBlock,
                                                        isInterleave, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_overwriteControl_createSuperNode",
                                        "unsupported data type for SuperNode creation");
      return nullptr;
   }
}

int TISP_overwriteControl_superNode_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t tpi;
   int32_t currentTestFail;
   int32_t fail = 0;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_overwriteControl_superNode_testParams_t *prm;
   TISP_overwriteControl_superNode_testParams_t  currPrm;
   TISP_overwriteControl_superNode_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_overwriteControl_superNode");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_overwriteControl_superNode.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, "
                        "Data size, Arch cycles, Warm Cycles, Warm/Arch cycles, Performance (GB/s), Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

#ifdef HOST_EMULATION
#if defined(_MSC_VER)
   /* pIntMmeBase = (uint8_t *) _aligned_malloc(L2SRAM_SIZE, L2SRAM_SIZE); */
#else
   /* pIntMmeBase     = (uint8_t *) memalign(128, L2SRAM_SIZE); */
#endif
#elif __C7X_VEC_SIZE_BITS__ == 512
   int32_t                retVal = 0;
   Sciclient_ConfigPrms_t sciClientCfg;
   Sciclient_configPrmsInit(&sciClientCfg);
   retVal = Sciclient_init(&sciClientCfg);
   if (retVal != 0) {
      printf("Sciclient Init Failed \n");
   }

   TISP::test_sciclientDmscGetVersion(NULL, 0);
   TISP::appC7xClecInitDru();
#else
   App_dmautilsClecInitDru();
#endif

   for (tpi = 0; tpi < test_cases; tpi++) {
      testNum = prm[tpi].testID;
      currPrm = prm[tpi];

      int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;

      currentTestFail = 0;

      size_t widthIn      = currPrm.widthIn;
      size_t heightIn     = currPrm.heightIn;
      size_t blockWidth   = currPrm.blockWidth;
      size_t blockHeight  = currPrm.blockHeight;
      size_t inPitch      = currPrm.inPitch;
      size_t outPitch     = currPrm.outPitch;
      size_t datasize     = AUDIOLIB_sizeof(currPrm.dataType);
      size_t isInterleave = currPrm.isInterleave;
      if (isInterleave == 1) {
         widthIn  = currPrm.heightIn;
         heightIn = currPrm.widthIn;
      }
      else {
         widthIn  = currPrm.widthIn;
         heightIn = currPrm.heightIn;
      }
      size_t gheightIn  = currPrm.heightIn;
      size_t outputSize = heightIn * outPitch;

      /* 2x buffer allocation for ping-pong buffers */
      auto pInputBlock0 = myL2Heap.allocate64ByteAligned<uint8_t>(2 * blockHeight * blockWidth * datasize);
      auto pFlags       = myL2Heap.allocate64ByteAligned<uint8_t>(gheightIn * sizeof(int32_t));
      auto pValues      = myL2Heap.allocate64ByteAligned<uint8_t>(gheightIn * sizeof(float));
      auto pOutputBlock = myL2Heap.allocate64ByteAligned<uint8_t>(2 * blockHeight * blockWidth * datasize);

      void *pOut = (void *) ddrBuffer;
      memset(pOut, 0, outputSize);

      /* Only run the test if the buffer allocations fit in the heap */
      if (pInputBlock0.get() && pFlags.get() && pValues.get() && pOutputBlock.get() && pOut) {

         // caller-owned parameter arrays of the node, they must outlive it
         const size_t numChannelsT = (isInterleave == 1) ? widthIn : heightIn;
         memcpy(pFlags.get(), currPrm.staticFlags, numChannelsT * sizeof(int32_t));
         memcpy(pValues.get(), currPrm.staticValues, numChannelsT * sizeof(float));

         TI_profile_start(TI_PROFILE_KERNEL_INIT);

         TISP::ErrorCtxt                errorCtx;
         TISP::SuperNode::superNodeVec *mySuperNodeVec = TISP_overwriteControl_createSuperNode(
             currPrm.staticIn0, pOut, pInputBlock0.get(), (int32_t *) pFlags.get(), (float *) pValues.get(),
             pOutputBlock.get(), widthIn, heightIn, outPitch, blockWidth, blockHeight, currPrm.dataType, isInterleave,
             errorCtx);

         if (!errorCtx.isSuccess()) {
            printf("\nError creating supernode: %s\n", errorCtx.getMessage());
            currentTestFail = 1;
            fail            = 1;
            continue;
         }

         TI_profile_stop();

         TI_profile_start(TI_PROFILE_KERNEL_OPT);

         // Execute the SuperNode
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         TISP_overwriteControl_deleteSuperNode(mySuperNodeVec);
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();

         /* The following for loop is to call kernel repeatedly so as to
          * train the branch predictor                                   */
         for (k = 0; k < NUM_REPS; k++) {

            mySuperNodeVec = TISP_overwriteControl_createSuperNode(
             currPrm.staticIn0, pOut, pInputBlock0.get(), (int32_t *) pFlags.get(), (float *) pValues.get(),
             pOutputBlock.get(), widthIn, heightIn, outPitch, blockWidth, blockHeight, currPrm.dataType, isInterleave,
             errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating supernode: %s\n", errorCtx.getMessage());
               currentTestFail = 1;
               fail            = 1;
               continue;
            }

            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

            // Execute the SuperNode
            TISP::execute::graph(mySuperNodeVec);

            TISP_overwriteControl_deleteSuperNode(mySuperNodeVec);
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();

            TI_profile_stop();
         }

         // get output to L1D
         int16_t outSum   = 0;
         int8_t *pOutTemp = (int8_t *) pOut; // treat output as bytes to be data type agnostic
         for (k = 0; k < outputSize; k++) {
            outSum += *pOutTemp;
            pOutTemp++;
         }

         // dummy store of outSum to insurpOutTempe that the compiler does not remove it.
         volatileSum = outSum;

         mySuperNodeVec = TISP_overwriteControl_createSuperNode(
             currPrm.staticIn0, pOut, pInputBlock0.get(), (int32_t *) pFlags.get(), (float *) pValues.get(),
             pOutputBlock.get(), widthIn, heightIn, outPitch, blockWidth, blockHeight, currPrm.dataType, isInterleave,
             errorCtx);

         if (!errorCtx.isSuccess()) {
            printf("\nError creating supernode: %s\n", errorCtx.getMessage());
            currentTestFail = 1;
            fail            = 1;
            continue;
         }

         // run warm instruction cache test
         TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

         // Execute the SuperNode
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         // The expected output is bit exact, NaN included: compare row by row, the padding is not part of the result
         status_ref_vs_opt = TI_TEST_KERNEL_PASS;
         for (size_t r = 0; r < heightIn; r++) {
            if (memcmp((uint8_t *) pOut + r * outPitch, (uint8_t *) currPrm.staticOut + r * widthIn * datasize,
                       widthIn * datasize) != 0) {
               status_ref_vs_opt = TI_TEST_KERNEL_FAIL;
            }
         }
         /* Set the 'fail' flag based on test vector comparison results */

         currentTestFail = ((status_ref_vs_opt == TI_TEST_KERNEL_FAIL) || (currentTestFail == 1)) ? 1 : 0;

         fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

         pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
         pProfile[3 * tpi + 1] = (int32_t) (TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM) / NUM_REPS);
         pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

         sprintf(desc, "%s generated input | Data size=%d ", testPatternString, AUDIOLIB_sizeof(currPrm.dataType));

         // write to CSV, must happen prior to write to screen because
         // TI_profile_formula_add clears values in counters
         uint64_t averageWarmCycles = pProfile[3 * tpi + 1];
         uint64_t dataSize          = heightIn * widthIn * AUDIOLIB_sizeof(currPrm.dataType);
         double   performanceGBPerSec =
             (double) 2 * dataSize /
             (double) averageWarmCycles; // 2*dataSize since we measure DDR/L2 bandwidth - I/P + O/P

         fprintf(fpOutputCSV,
                 "TISP_overwriteControl_superNode, %d, %ld,"
                 "%ld, %ld, %.2f, %.2f, %d\n",
                 testNum, dataSize, archCycles, averageWarmCycles, ((double) averageWarmCycles / (double) archCycles),
                 performanceGBPerSec, !currentTestFail);

         TI_profile_add_test(testNum++, currPrm.widthIn * currPrm.heightIn, 0, 0, currentTestFail, desc);
         TISP_overwriteControl_deleteSuperNode(mySuperNodeVec);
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

   } // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile) { return TISP_overwriteControl_superNode_d(&pProfile[0], 0); }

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
