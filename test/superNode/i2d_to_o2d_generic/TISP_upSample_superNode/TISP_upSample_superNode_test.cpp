// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"
#include "TISP_upSample_superNode_idat.h"
#include <TISP_ErrorCtxt.hpp>
#include <audiolib.h>
#include <tisp.hpp>

#include "../../../src/superNode/TISP_dmaUtils.hpp"
#include "TISP_superNode.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include "drivers/sciclient/include/tisci/lpm/tisci_lpm.h"
#include <TISP_upSample.hpp>
#include <kernel/dpl/CacheP.h>

#if SOC == j722s
#define L2SRAM_HEAP_SIZE (1024 * 1024) // 1 MB
#elif SOC == AM62A || AM62D
#define L2SRAM_HEAP_SIZE (800 * 1024) // 800 KB
#elif SOC == AM275
#define L2SRAM_HEAP_SIZE (2048 * 1024) // 2MB KB
#endif

#define TOTAL_DMA_CHANNELS (3)

/* DMA transfer counts (bytes of one block row, rows per block, blocks per dimension) are 16-bit */
#define DMA_ICNT_MAX (0xFFFFU)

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

/**
 * Buffer geometry of one test case, in memory layout (planar: rows = channels, interleaved: rows = samples).
 *
 * The supernode moves whole blocks between DDR and L2 and runs the UpSample node once per block. Zero insertion
 * maps input sample k to output sample phase + k * upSampleRatio, so a block of blockSamples input samples produces
 * exactly upSampleRatio * blockSamples output samples at the matching place in the whole output: the stitched block
 * outputs equal one upsample of the whole signal for any block size. Input and output have the same number of
 * blocks; only the sample axis grows by upSampleRatio.
 */
struct UpSampleSuperNodeDims {
   size_t widthIn, heightIn;           /* whole input                   */
   size_t widthOut, heightOut;         /* whole output                  */
   size_t blockWidthIn, blockHeightIn; /* one input block (dense in L2) */
   size_t blockWidthOut, blockHeightOut;
   size_t inPitch;      /* bytes, dense static input                   */
   size_t outPitch;     /* bytes, DDR output                           */
   size_t inBlockBytes; /* one input block                             */
   size_t outBlockBytes;
};

static const char *TISP_upSample_superNode_getDims(const TISP_upSample_superNode_testParams_t &prm,
                                                   UpSampleSuperNodeDims                      &d)
{
   const size_t dataSize      = AUDIOLIB_sizeof(prm.dataType);
   const size_t upSampleRatio = prm.upSampleRatio;

   if ((dataSize == 0U) || (upSampleRatio < 1U) || (prm.phase >= upSampleRatio)) {
      return "unsupported data type, upSampleRatio or phase";
   }
   if ((prm.blockSamples == 0U) || (prm.blockChannels == 0U) || ((prm.numSamples % prm.blockSamples) != 0U) ||
       ((prm.numChannels % prm.blockChannels) != 0U)) {
      return "blocks must divide numSamples and numChannels exactly";
   }

   const size_t numSamplesOut   = prm.numSamples * upSampleRatio;
   const size_t blockSamplesOut = prm.blockSamples * upSampleRatio;

   if (prm.isInterleave == 1U) {
      d.widthIn        = prm.numChannels;
      d.heightIn       = prm.numSamples;
      d.widthOut       = prm.numChannels;
      d.heightOut      = numSamplesOut;
      d.blockWidthIn   = prm.blockChannels;
      d.blockHeightIn  = prm.blockSamples;
      d.blockWidthOut  = prm.blockChannels;
      d.blockHeightOut = blockSamplesOut;
   }
   else {
      d.widthIn        = prm.numSamples;
      d.heightIn       = prm.numChannels;
      d.widthOut       = numSamplesOut;
      d.heightOut      = prm.numChannels;
      d.blockWidthIn   = prm.blockSamples;
      d.blockHeightIn  = prm.blockChannels;
      d.blockWidthOut  = blockSamplesOut;
      d.blockHeightOut = prm.blockChannels;
   }

   d.inPitch       = d.widthIn * dataSize;
   d.outPitch      = static_cast<size_t>(prm.outPitch);
   d.inBlockBytes  = d.blockWidthIn * d.blockHeightIn * dataSize;
   d.outBlockBytes = d.blockWidthOut * d.blockHeightOut * dataSize;

   if (d.outPitch < (d.widthOut * dataSize)) {
      return "outPitch is smaller than one output row";
   }
   /* Both the input and the (larger) output block are moved by DMA */
   if (((d.blockWidthIn * dataSize) > DMA_ICNT_MAX) || (d.blockHeightIn > DMA_ICNT_MAX) ||
       ((d.widthIn / d.blockWidthIn) > DMA_ICNT_MAX) || ((d.heightIn / d.blockHeightIn) > DMA_ICNT_MAX) ||
       ((d.blockWidthOut * dataSize) > DMA_ICNT_MAX) || (d.blockHeightOut > DMA_ICNT_MAX)) {
      return "block dimensions exceed the 16-bit DMA transfer counts";
   }

   return nullptr;
}

void TISP_upSample_deleteSuperNode(TISP::SuperNode::superNodeVec *mySuperNodeVec)
{
   delete (mySuperNodeVec);
   return;
}

template <typename T>
static TISP::SuperNode::superNodeVec *TISP_upSample_createSuperNodeT(void                        *pIn,
                                                                     void                        *pOut,
                                                                     void                        *pInputBlock,
                                                                     void                        *pOutputBlock,
                                                                     const UpSampleSuperNodeDims &d,
                                                                     uint32_t                     upSampleRatio,
                                                                     uint32_t                     phase,
                                                                     uint32_t                     isInterleave,
                                                                     TISP::ErrorCtxt             &errorCtx)
{
   // The node works on one dense L2 block: pitch is the block row
   const TISP::TISP_BufDesc2D inDesc = {
       pInputBlock,     TISP::ElementDType<T>::value, d.blockWidthIn,
       d.blockHeightIn, d.blockWidthIn * sizeof(T),   static_cast<uint8_t>(isInterleave)};
   const TISP::TISP_BufDesc2D outDesc = {
       pOutputBlock,     TISP::ElementDType<T>::value, d.blockWidthOut,
       d.blockHeightOut, d.blockWidthOut * sizeof(T),  static_cast<uint8_t>(isInterleave)};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   TISP::AUDIOLIB::UpSampleConfig config;
   config.upSampleRatio = upSampleRatio;
   config.phase         = phase;

   auto k0 = std::make_unique<TISP::AUDIOLIB::UpSample<T>>(&inputs, &outputs, &config, "UpSample", 0, errorCtx);

   if (!errorCtx.isSuccess()) {
      printf("\nError creating UpSample node: %s\n", errorCtx.getMessage());
      return nullptr;
   }

   auto myOpVec0 = std::make_unique<TISP::opVec>();
   myOpVec0->push_back(std::move(k0));

   auto mySuperNodeVec = new TISP::SuperNode::superNodeVec();

   auto s0 = std::make_unique<TISP::SuperNode::I2dToO2dDiffDims<T, T>>(
       std::move(myOpVec0), (T *) pIn, (T *) pOut, (T *) pInputBlock, (T *) pOutputBlock, d.widthIn, d.heightIn,
       d.widthOut, d.heightOut, d.blockWidthIn, d.blockHeightIn, d.blockWidthOut, d.blockHeightOut, d.inPitch,
       d.outPitch, TOTAL_DMA_CHANNELS);
   mySuperNodeVec->push_back(std::move(s0));

   return mySuperNodeVec;
}

TISP::SuperNode::superNodeVec *TISP_upSample_createSuperNode(void                        *pIn,
                                                             void                        *pOut,
                                                             void                        *pInputBlock,
                                                             void                        *pOutputBlock,
                                                             const UpSampleSuperNodeDims &d,
                                                             uint32_t                     dataType,
                                                             uint32_t                     upSampleRatio,
                                                             uint32_t                     phase,
                                                             uint32_t                     isInterleave,
                                                             TISP::ErrorCtxt             &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return TISP_upSample_createSuperNodeT<float>(pIn, pOut, pInputBlock, pOutputBlock, d, upSampleRatio, phase,
                                                   isInterleave, errorCtx);
   }
   else if (dataType == AUDIOLIB_FLOAT64) {
      return TISP_upSample_createSuperNodeT<double>(pIn, pOut, pInputBlock, pOutputBlock, d, upSampleRatio, phase,
                                                    isInterleave, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_upSample_createSuperNode",
                                        "unsupported data type for SuperNode creation");
      return nullptr;
   }
}

int TISP_upSample_superNode_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t tpi;
   int32_t currentTestFail;
   int32_t fail = 0;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;

   TISP_upSample_superNode_testParams_t *prm;
   TISP_upSample_superNode_testParams_t  currPrm;
   TISP_upSample_superNode_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_upSample_superNode");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_upSample_superNode.csv", "w");
   fprintf(fpOutputCSV, "Kernel, Test ID, "
                        "Data size, Arch cycles, Warm Cycles, Warm/Arch cycles, Performance (GB/s), Pass/Fail\n");

   // creates custom heap object
   UnitTestHeap myL2Heap(&l2SramHeap[0], L2SRAM_HEAP_SIZE);

#ifdef HOST_EMULATION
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

      const size_t          dataSize = AUDIOLIB_sizeof(currPrm.dataType);
      UpSampleSuperNodeDims d        = {};
      const char           *dimsErr  = TISP_upSample_superNode_getDims(currPrm, d);
      if (dimsErr != nullptr) {
         printf("\nTest %u: invalid test case: %s\n", testNum, dimsErr);
         fail = 1;
         continue;
      }

      const size_t outputSize = d.heightOut * d.outPitch; // DDR output, rows at outPitch

      /* 2x block allocation for ping-pong buffers */
      auto pInputBlock  = myL2Heap.allocate64ByteAligned<uint8_t>(2 * d.inBlockBytes);
      auto pOutputBlock = myL2Heap.allocate64ByteAligned<uint8_t>(2 * d.outBlockBytes);

      void *pOut = (void *) ddrBuffer;

      /* Only run the test if the buffer allocations fit in the heap and the output fits in DDR */
      if (pInputBlock.get() && pOutputBlock.get() && (outputSize <= sizeof(ddrBuffer))) {
         memset(pOut, 0, outputSize);

         TI_profile_start(TI_PROFILE_KERNEL_INIT);

         TISP::ErrorCtxt                errorCtx;
         TISP::SuperNode::superNodeVec *mySuperNodeVec = TISP_upSample_createSuperNode(
             currPrm.staticIn0, pOut, pInputBlock.get(), pOutputBlock.get(), d, currPrm.dataType, currPrm.upSampleRatio,
             currPrm.phase, currPrm.isInterleave, errorCtx);

         if (!errorCtx.isSuccess()) {
            printf("\nError creating supernode: %s\n", errorCtx.getMessage());
            TI_profile_stop();
            fail = 1;
            continue;
         }

         TI_profile_stop();

         TI_profile_start(TI_PROFILE_KERNEL_OPT);

         // Execute the SuperNode
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         TISP_upSample_deleteSuperNode(mySuperNodeVec);
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();

         /* The following for loop is to call kernel repeatedly so as to
          * train the branch predictor                                   */
         for (k = 0; k < NUM_REPS; k++) {

            mySuperNodeVec = TISP_upSample_createSuperNode(
                currPrm.staticIn0, pOut, pInputBlock.get(), pOutputBlock.get(), d, currPrm.dataType,
                currPrm.upSampleRatio, currPrm.phase, currPrm.isInterleave, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating supernode: %s\n", errorCtx.getMessage());
               currentTestFail = 1;
               break;
            }

            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

            // Execute the SuperNode
            TISP::execute::graph(mySuperNodeVec);

            TISP_upSample_deleteSuperNode(mySuperNodeVec);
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

         // dummy store of outSum to insure that the compiler does not remove it.
         volatileSum = outSum;

         /* Clear the output so the final comparison checks this run only */
         memset(pOut, 0, outputSize);

         mySuperNodeVec = TISP_upSample_createSuperNode(currPrm.staticIn0, pOut, pInputBlock.get(), pOutputBlock.get(),
                                                        d, currPrm.dataType, currPrm.upSampleRatio, currPrm.phase,
                                                        currPrm.isInterleave, errorCtx);

         if (!errorCtx.isSuccess()) {
            printf("\nError creating supernode: %s\n", errorCtx.getMessage());
            fail = 1;
            continue;
         }

         // run warm instruction cache test
         TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

         // Execute the SuperNode
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         /* Zero insertion copies samples exactly; the static reference passes through decimal text, so it is compared
          * with the usual small tolerance. The reference is dense, the DDR output rows are outPitch apart. */
         if (currPrm.staticOut != nullptr) {
            status_ref_vs_opt = TI_compare_mem_2DDualStride_float((void *) pOut, (void *) currPrm.staticOut, 0.001,
                                                                  (double) powf(2, -10), d.widthOut, d.heightOut,
                                                                  d.outPitch, d.widthOut * dataSize, dataSize);
         }
         else {
            /* Set to pass since it wasn't supposed to run. */
            status_ref_vs_opt = TI_TEST_KERNEL_PASS;
         }
         /* Set the 'fail' flag based on test vector comparison results */

         currentTestFail = ((status_ref_vs_opt == TI_TEST_KERNEL_FAIL) || (currentTestFail == 1)) ? 1 : 0;

         fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

         pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
         pProfile[3 * tpi + 1] = (int32_t) (TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM) / NUM_REPS);
         pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

         sprintf(desc, "%s generated input | Data size=%d | upSampleRatio=%u, phase=%u, isInterleave=%u, block=%ux%u",
                 testPatternString, AUDIOLIB_sizeof(currPrm.dataType), currPrm.upSampleRatio, currPrm.phase,
                 currPrm.isInterleave, currPrm.blockChannels, currPrm.blockSamples);

         // write to CSV, must happen prior to write to screen because
         // TI_profile_formula_add clears values in counters
         uint64_t averageWarmCycles = pProfile[3 * tpi + 1];
         uint64_t inDataSize        = d.heightIn * d.widthIn * dataSize;
         uint64_t outDataSize       = d.heightOut * d.widthOut * dataSize;
         double   performanceGBPerSec =
             (double) (inDataSize + outDataSize) / (double) averageWarmCycles; // DDR/L2 bandwidth - I/P + O/P

         fprintf(fpOutputCSV,
                 "TISP_upSample_superNode, %d, %ld,"
                 "%ld, %ld, %.2f, %.2f, %d\n",
                 testNum, inDataSize, archCycles, averageWarmCycles, ((double) averageWarmCycles / (double) archCycles),
                 performanceGBPerSec, !currentTestFail);

         TI_profile_add_test(testNum++, currPrm.numChannels * currPrm.numSamples, 0, 0, currentTestFail, desc);
         TISP_upSample_deleteSuperNode(mySuperNodeVec);
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();
      }
      else {
         sprintf(desc, "Data size=%d, numChannels=%d, numSamples=%d, block=%dx%d", AUDIOLIB_sizeof(currPrm.dataType),
                 currPrm.numChannels, currPrm.numSamples, currPrm.blockChannels, currPrm.blockSamples);
         TI_profile_skip_test(desc);
         // clear the counters between runs; normally handled by
         // TI_profile_add_test
         TI_profile_clear_run_stats();
      } // end of memory allocation successful?

   } // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   (void) LevelOfFeedback;

   return fail;
}

int test_main(uint32_t *pProfile) { return TISP_upSample_superNode_d(&pProfile[0], 0); }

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
