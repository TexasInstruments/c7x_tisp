// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_blockSizeConverter_superNode_idat.h"
#include "TISP_test.h"
#include <TISP_ErrorCtxt.hpp>
#include <dsplib.h>
#include <tisp.hpp>

#include "../../../src/superNode/TISP_dmaUtils.hpp"
#include "TISP_superNode.hpp"
#include "common/DSPLIB_bufParams.h"
#include "drivers/sciclient/include/tisci/lpm/tisci_lpm.h"
#include <TISP_blockSizeConverter.hpp>
#include <kernel/dpl/CacheP.h>

#include <algorithm>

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
 * The supernode moves whole blocks between DDR and L2 and runs the BlockSizeConverter node once per block. Every block
 * has all the channels, since the node keeps samples per channel: an input block of blockSamples samples gives an
 * output block of outSamples samples, and the output blocks follow one another along the sample axis.
 */
struct BlockSizeConverterSuperNodeDims {
   size_t widthIn, heightIn;           /* whole input                   */
   size_t widthOut, heightOut;         /* whole output                  */
   size_t blockWidthIn, blockHeightIn; /* one input block (dense in L2) */
   size_t blockWidthOut, blockHeightOut;
   size_t inPitch;      /* bytes, dense static input                   */
   size_t outPitch;     /* bytes, DDR output                           */
   size_t inBlockBytes; /* one input block                             */
   size_t outBlockBytes;
};

static const char *TISP_blockSizeConverter_superNode_getDims(const TISP_blockSizeConverter_superNode_testParams_t &prm,
                                                             BlockSizeConverterSuperNodeDims                      &d)
{
   const size_t dataSize = DSPLIB_sizeof(prm.dataType);

   if (dataSize == 0U) {
      return "unsupported data type";
   }
   if ((prm.blockSamples == 0U) || ((prm.numSamples % prm.blockSamples) != 0U)) {
      return "blocks must divide numSamples exactly";
   }
   if (prm.numSamples == prm.blockSamples) {
      return "the supernode needs at least 2 blocks";
   }

   const size_t numSamplesOut = (prm.numSamples / prm.blockSamples) * prm.outSamples;

   if (prm.isInterleave == 1U) {
      d.widthIn        = prm.numChannels;
      d.heightIn       = prm.numSamples;
      d.widthOut       = prm.numChannels;
      d.heightOut      = numSamplesOut;
      d.blockWidthIn   = prm.numChannels;
      d.blockHeightIn  = prm.blockSamples;
      d.blockWidthOut  = prm.numChannels;
      d.blockHeightOut = prm.outSamples;
   }
   else {
      d.widthIn        = prm.numSamples;
      d.heightIn       = prm.numChannels;
      d.widthOut       = numSamplesOut;
      d.heightOut      = prm.numChannels;
      d.blockWidthIn   = prm.blockSamples;
      d.blockHeightIn  = prm.numChannels;
      d.blockWidthOut  = prm.outSamples;
      d.blockHeightOut = prm.numChannels;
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

void TISP_blockSizeConverter_deleteSuperNode(TISP::SuperNode::superNodeVec *mySuperNodeVec)
{
   delete (mySuperNodeVec);
   return;
}

/* Describes the state buffer as packed rows; a copy needs no state, but a descriptor has at least one element */
static TISP::TISP_BufDesc2D
TISP_blockSizeConverter_getStateDesc(const TISP_blockSizeConverter_superNode_testParams_t &prm, uint32_t *pAlign)
{
   DSPLIB_bufParams2D_t bufParamsState = {};
   DSPLIB_blockSizeConverter_getStateBufferDesc(prm.dataType, prm.isInterleave, prm.numChannels, prm.blockSamples,
                                                prm.outSamples, &bufParamsState, pAlign);

   const size_t         dataSize  = DSPLIB_sizeof(prm.dataType);
   TISP::TISP_BufDesc2D stateDesc = {};
   stateDesc.width                = std::max<size_t>(bufParamsState.stride_y / dataSize, 1U);
   stateDesc.height               = std::max<size_t>(bufParamsState.dim_y, 1U);
   stateDesc.pitchBytes           = stateDesc.width * dataSize;
   stateDesc.isInterleave         = static_cast<uint8_t>(prm.isInterleave);
   *pAlign                        = std::max<uint32_t>(*pAlign, 64U);
   return stateDesc;
}

template <typename T>
static TISP::SuperNode::superNodeVec *
TISP_blockSizeConverter_createSuperNodeT(void                                                 *pIn,
                                         void                                                 *pOut,
                                         void                                                 *pInputBlock,
                                         void                                                 *pOutputBlock,
                                         void                                                 *pState,
                                         const BlockSizeConverterSuperNodeDims                &d,
                                         const TISP_blockSizeConverter_superNode_testParams_t &prm,
                                         TISP::ErrorCtxt                                      &errorCtx)
{
   const uint8_t isInterleave = static_cast<uint8_t>(prm.isInterleave);

   // The node works on one dense L2 block: pitch is the block row
   const TISP::TISP_BufDesc2D inDesc  = {pInputBlock,     TISP::ElementDType<T>::value, d.blockWidthIn,
                                         d.blockHeightIn, d.blockWidthIn * sizeof(T),   isInterleave};
   const TISP::TISP_BufDesc2D outDesc = {pOutputBlock,     TISP::ElementDType<T>::value, d.blockWidthOut,
                                         d.blockHeightOut, d.blockWidthOut * sizeof(T),  isInterleave};

   uint32_t             stateAlign = 0U;
   TISP::TISP_BufDesc2D stateDesc  = TISP_blockSizeConverter_getStateDesc(prm, &stateAlign);
   stateDesc.pBuf                  = pState;
   stateDesc.dataType              = TISP::ElementDType<T>::value;

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDesc, 1U};

   TISP::DSPLIB::BlockSizeConverterConfig config;
   config.outBlockSize = prm.outBlockSize;

   auto k0 = std::make_unique<TISP::DSPLIB::BlockSizeConverter<T>>(&inputs, &outputs, &states, &config,
                                                                   "BlockSizeConverter", 0, errorCtx);

   if (!errorCtx.isSuccess()) {
      printf("\nError creating BlockSizeConverter node: %s\n", errorCtx.getMessage());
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

TISP::SuperNode::superNodeVec *
TISP_blockSizeConverter_createSuperNode(void                                                 *pIn,
                                        void                                                 *pOut,
                                        void                                                 *pInputBlock,
                                        void                                                 *pOutputBlock,
                                        void                                                 *pState,
                                        const BlockSizeConverterSuperNodeDims                &d,
                                        const TISP_blockSizeConverter_superNode_testParams_t &prm,
                                        TISP::ErrorCtxt                                      &errorCtx)
{
   const uint32_t dataType = prm.dataType;

   if (dataType == DSPLIB_INT8) {
      return TISP_blockSizeConverter_createSuperNodeT<int8_t>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                              errorCtx);
   }
   else if (dataType == DSPLIB_UINT8) {
      return TISP_blockSizeConverter_createSuperNodeT<uint8_t>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                               errorCtx);
   }
   else if (dataType == DSPLIB_INT16) {
      return TISP_blockSizeConverter_createSuperNodeT<int16_t>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                               errorCtx);
   }
   else if (dataType == DSPLIB_UINT16) {
      return TISP_blockSizeConverter_createSuperNodeT<uint16_t>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                                errorCtx);
   }
   else if (dataType == DSPLIB_INT32) {
      return TISP_blockSizeConverter_createSuperNodeT<int32_t>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                               errorCtx);
   }
   else if (dataType == DSPLIB_UINT32) {
      return TISP_blockSizeConverter_createSuperNodeT<uint32_t>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                                errorCtx);
   }
   else if (dataType == DSPLIB_INT64) {
      return TISP_blockSizeConverter_createSuperNodeT<int64_t>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                               errorCtx);
   }
   else if (dataType == DSPLIB_UINT64) {
      return TISP_blockSizeConverter_createSuperNodeT<uint64_t>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                                errorCtx);
   }
   else if (dataType == DSPLIB_FLOAT32) {
      return TISP_blockSizeConverter_createSuperNodeT<float>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                             errorCtx);
   }
   else if (dataType == DSPLIB_FLOAT64) {
      return TISP_blockSizeConverter_createSuperNodeT<double>(pIn, pOut, pInputBlock, pOutputBlock, pState, d, prm,
                                                              errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_blockSizeConverter_createSuperNode",
                                        "unsupported data type for SuperNode creation");
      return nullptr;
   }
}

int TISP_blockSizeConverter_superNode_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t tpi;
   int32_t currentTestFail;
   int32_t fail = 0;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;

   TISP_blockSizeConverter_superNode_testParams_t *prm;
   TISP_blockSizeConverter_superNode_testParams_t  currPrm;
   TISP_blockSizeConverter_superNode_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_blockSizeConverter_superNode");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_blockSizeConverter_superNode.csv", "w");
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

      const size_t                    dataSize = DSPLIB_sizeof(currPrm.dataType);
      BlockSizeConverterSuperNodeDims d        = {};
      const char                     *dimsErr  = TISP_blockSizeConverter_superNode_getDims(currPrm, d);
      if (dimsErr != nullptr) {
         printf("\nTest %u: invalid test case: %s\n", testNum, dimsErr);
         fail = 1;
         continue;
      }

      const size_t outputSize = d.heightOut * d.outPitch; // DDR output, rows at outPitch

      /* 2x block allocation for ping-pong buffers */
      auto pInputBlock  = myL2Heap.allocate64ByteAligned<uint8_t>(2 * d.inBlockBytes);
      auto pOutputBlock = myL2Heap.allocate64ByteAligned<uint8_t>(2 * d.outBlockBytes);

      // A circular state buffer must be aligned to its own size
      uint32_t             stateAlign = 0U;
      TISP::TISP_BufDesc2D stateDesc  = TISP_blockSizeConverter_getStateDesc(currPrm, &stateAlign);
      auto pState = myL2Heap.allocateCustomAligned<uint8_t>(stateDesc.height * stateDesc.pitchBytes, stateAlign);

      void *pOut = (void *) ddrBuffer;

      /* Only run the test if the buffer allocations fit in the heap and the output fits in DDR */
      if (pInputBlock.get() && pOutputBlock.get() && pState.get() && (outputSize <= sizeof(ddrBuffer))) {
         void *pInBlock  = pInputBlock.get();
         void *pOutBlock = pOutputBlock.get();
         void *pKept     = pState.get();
         memset(pOut, 0, outputSize);

         TI_profile_start(TI_PROFILE_KERNEL_INIT);

         TISP::ErrorCtxt                errorCtx;
         TISP::SuperNode::superNodeVec *mySuperNodeVec = TISP_blockSizeConverter_createSuperNode(
             currPrm.staticIn0, pOut, pInBlock, pOutBlock, pKept, d, currPrm, errorCtx);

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

         TISP_blockSizeConverter_deleteSuperNode(mySuperNodeVec);
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();

         /* The following for loop is to call kernel repeatedly so as to
          * train the branch predictor                                   */
         for (k = 0; k < NUM_REPS; k++) {

            mySuperNodeVec = TISP_blockSizeConverter_createSuperNode(currPrm.staticIn0, pOut, pInBlock, pOutBlock,
                                                                     pKept, d, currPrm, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating supernode: %s\n", errorCtx.getMessage());
               currentTestFail = 1;
               break;
            }

            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

            // Execute the SuperNode
            TISP::execute::graph(mySuperNodeVec);

            TISP_blockSizeConverter_deleteSuperNode(mySuperNodeVec);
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

         mySuperNodeVec = TISP_blockSizeConverter_createSuperNode(currPrm.staticIn0, pOut, pInBlock, pOutBlock, pKept,
                                                                  d, currPrm, errorCtx);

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

         /* Samples are only moved, so the match is exact. The reference is dense, the DDR output rows are outPitch
          * apart. */
         if (currPrm.staticOut != nullptr) {
            status_ref_vs_opt = TI_compare_mem_2DDualStride((void *) pOut, (void *) currPrm.staticOut, 0, 0, d.widthOut,
                                                            d.heightOut, d.outPitch, d.widthOut * dataSize, dataSize);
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

         sprintf(desc, "%s generated input | Data size=%d | outBlockSize=%d, isInterleave=%u, block=%ux%u",
                 testPatternString, DSPLIB_sizeof(currPrm.dataType), currPrm.outBlockSize, currPrm.isInterleave,
                 currPrm.numChannels, currPrm.blockSamples);

         // write to CSV, must happen prior to write to screen because
         // TI_profile_formula_add clears values in counters
         uint64_t averageWarmCycles = pProfile[3 * tpi + 1];
         uint64_t inDataSize        = d.heightIn * d.widthIn * dataSize;
         uint64_t outDataSize       = d.heightOut * d.widthOut * dataSize;
         double   performanceGBPerSec =
             (double) (inDataSize + outDataSize) / (double) averageWarmCycles; // DDR/L2 bandwidth - I/P + O/P

         fprintf(fpOutputCSV,
                 "TISP_blockSizeConverter_superNode, %d, %ld,"
                 "%ld, %ld, %.2f, %.2f, %d\n",
                 testNum, inDataSize, archCycles, averageWarmCycles, ((double) averageWarmCycles / (double) archCycles),
                 performanceGBPerSec, !currentTestFail);

         TI_profile_add_test(testNum++, currPrm.numChannels * currPrm.numSamples, 0, 0, currentTestFail, desc);
         TISP_blockSizeConverter_deleteSuperNode(mySuperNodeVec);
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();
      }
      else {
         sprintf(desc, "Data size=%d, numChannels=%d, numSamples=%d, block=%dx%d", DSPLIB_sizeof(currPrm.dataType),
                 currPrm.numChannels, currPrm.numSamples, currPrm.numChannels, currPrm.blockSamples);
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

int test_main(uint32_t *pProfile) { return TISP_blockSizeConverter_superNode_d(&pProfile[0], 0); }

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
