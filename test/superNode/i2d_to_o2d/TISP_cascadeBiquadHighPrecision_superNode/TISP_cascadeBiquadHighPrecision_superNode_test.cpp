// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../../../src/superNode/TISP_dmaUtils.hpp"
#include "../../common/TISP_unit_test_l2_heap.hpp"
#include "TISP_test.h"
#include <TISP_ErrorCtxt.hpp>
#include <dsplib.h>
#include <kernel/dpl/CacheP.h>
#include <tisp.hpp>
#include <vector>
// include test data for this kernel
#include "TISP_cascadeBiquadHighPrecision_superNode_idat.h"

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

TISP::SuperNode::superNodeVec *
TISP_cascadeBiquadHighPrecision_createSuperNode(const TISP_cascadeBiquadHighPrecision_superNode_testParams_t &prm,
                                                void                                                         *pOut,
                                                void            *pInputBlock,
                                                void            *pFilterVarBlock,
                                                void            *pCoeffsBlock,
                                                void            *pOutputBlock,
                                                TISP::ErrorCtxt &errorCtx)
{
   if (prm.dataType == DSPLIB_FLOAT32) {
      const size_t numChannels = prm.numChannels;
      const size_t pitchBytes  = numChannels * sizeof(float);
      const size_t stateRows = static_cast<size_t>(prm.numStages) * DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS;

      const TISP::TISP_BufDesc2D inDesc = {pInputBlock, TISP::Types::kFloat32, numChannels, prm.blockHeight, pitchBytes,
                                           1U};
      const TISP::TISP_BufDesc2D outDesc = {
          pOutputBlock, TISP::Types::kFloat32, numChannels, prm.blockHeight, pitchBytes, 1U};
      TISP::DSPLIB::CascadeBiquadHighPrecisionConfig config;
      config.numStages       = prm.numStages;
      config.enableNChCoeffs = (prm.enableNChCoeffs != 0U);
      config.smoothingTimeMs = prm.smoothingTimeMs;
      config.sampleRate      = prm.sampleRate;

      const size_t numCoeffs = TISP::DSPLIB::CascadeBiquadHighPrecision<float>::calcCoeffsSize(numChannels, config);
      const TISP::TISP_BufDesc2D stateDescs[2] = {
          {pFilterVarBlock, TISP::Types::kFloat32, numChannels, stateRows, pitchBytes, 1U},
          {pCoeffsBlock, TISP::Types::kFloat32, numCoeffs, 1U, numCoeffs * sizeof(float), 1U}};

      const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
      const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
      const TISP::TISP_BufDescList states  = {stateDescs, 2U};

      TISP::DSPLIB::CascadeBiquadHighPrecisionTunableParams<float> defaultParams;
      defaultParams.pRawCoeffs = const_cast<float *>(static_cast<const float *>(prm.staticRawCoeff));

      auto k0 = std::make_unique<TISP::DSPLIB::CascadeBiquadHighPrecision<float>>(
          &inputs, &outputs, &states, &config, &defaultParams, "CascadeBiquadHighPrecision", 0, errorCtx);

      if (!errorCtx.isSuccess()) {
         printf("\nError creating CascadeBiquadHighPrecision<float> node: %s\n", errorCtx.getMessage());
         return nullptr;
      }

      auto myOpVec = std::make_unique<TISP::opVec>();

      myOpVec->push_back(std::move(k0));

      auto s0 = std::make_unique<TISP::SuperNode::I2dToO2d<float, float>>(
          std::move(myOpVec), (float *) prm.staticIn, (float *) pOut, (float *) pInputBlock, (float *) pOutputBlock,
          numChannels, prm.dataSize, numChannels, prm.blockHeight, pitchBytes, pitchBytes, (TOTAL_DMA_CHANNELS));

      auto mySuperNodeVec = new TISP::SuperNode::superNodeVec();

      mySuperNodeVec->push_back(std::move(s0));

      return mySuperNodeVec;
   }
   else {
      errorCtx.setInvalidParameterError("TISP_cascadeBiquadHighPrecision_createSuperNode",
                                        "unsupported data type for SuperNode creation");
      return nullptr;
   }
}

int TISP_cascadeBiquadHighPrecision_superNode_d(uint32_t *pProfile)
{
   int32_t tpi;
   int32_t currentTestFail;
   int32_t fail = 0;

   uint32_t testNum;
   uint64_t archCycles = 0;

   TISP_cascadeBiquadHighPrecision_superNode_testParams_t *prm;
   TISP_cascadeBiquadHighPrecision_superNode_testParams_t  currPrm;
   TISP_cascadeBiquadHighPrecision_superNode_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_cascadeBiquadHighPrecision_superNode");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_cascadeBiquadHighPrecision_superNode.csv", "w+");
   fprintf(fpOutputCSV, "Kernel, Test ID, "
                        "Data size, Arch cycles, Warm Cycles, Pass/Fail\n");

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

      int32_t statusRefVsOpt = TI_TEST_KERNEL_FAIL;

      currentTestFail = 0;

      const size_t numChannels = currPrm.numChannels;
      const size_t datasize    = DSPLIB_sizeof(currPrm.dataType);
      const size_t stateBytes  = static_cast<size_t>(currPrm.numStages) *
                                DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS * numChannels * datasize;
      const size_t outputSize = static_cast<size_t>(currPrm.dataSize) * numChannels * datasize;

      TISP::DSPLIB::CascadeBiquadHighPrecisionConfig config;
      config.numStages       = currPrm.numStages;
      config.enableNChCoeffs = (currPrm.enableNChCoeffs != 0U);
      config.smoothingTimeMs = currPrm.smoothingTimeMs;
      config.sampleRate      = currPrm.sampleRate;

      const size_t numCoeffs = TISP::DSPLIB::CascadeBiquadHighPrecision<float>::calcCoeffsSize(numChannels, config);

      /* 2x buffer allocation for ping-pong buffers except state buffers */
      auto pInputBlock     = myL2Heap.allocate64ByteAligned<uint8_t>(2 * currPrm.blockHeight * numChannels * datasize);
      auto pFilterVarBlock = myL2Heap.allocate64ByteAligned<uint8_t>(stateBytes);
      auto pCoeffsBlock    = myL2Heap.allocate64ByteAligned<float>(numCoeffs);
      auto pOutputBlock    = myL2Heap.allocate64ByteAligned<uint8_t>(2 * currPrm.blockHeight * numChannels * datasize);

      void *pOut = (void *) ddrBuffer;
      memset(pOut, 0, outputSize);

      /* Only run the test if the buffer allocations fit in the heap */
      if (pInputBlock.get() && pFilterVarBlock.get() && pCoeffsBlock.get() && pOutputBlock.get() && pOut) {

         TI_profile_start(TI_PROFILE_KERNEL_INIT);

         TISP::ErrorCtxt                errorCtx;
         TISP::SuperNode::superNodeVec *mySuperNodeVec = TISP_cascadeBiquadHighPrecision_createSuperNode(
             currPrm, pOut, pInputBlock.get(), pFilterVarBlock.get(), pCoeffsBlock.get(), pOutputBlock.get(), errorCtx);

         TI_profile_stop();

         if (!errorCtx.isSuccess()) {
            printf("\nError creating supernode: %s\n", errorCtx.getMessage());
            fail = 1;
            TISP::handleAllocator().reset();
            TISP::nodeAllocator().reset();
            continue;
         }

         TI_profile_start(TI_PROFILE_KERNEL_OPT);

         // Execute the super node
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         // initialize state values to 0
         memset(pFilterVarBlock.get(), 0, stateBytes);

         /* The following for loop is to call kernel repeatedly so as to
          * train the branch predictor                                   */
         for (uint32_t repIdx = 0U; repIdx < NUM_REPS; repIdx++) {

            TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

            // Execute the super node
            TISP::execute::graph(mySuperNodeVec);

            TI_profile_stop();

            // initialize state values to 0
            memset(pFilterVarBlock.get(), 0, stateBytes);
         }

         // get output to L1D
         int16_t outSum   = 0;
         int8_t *pOutTemp = (int8_t *) pOut; // treat output as bytes to be data type agnostic
         for (size_t byteIdx = 0U; byteIdx < outputSize; byteIdx++) {
            outSum += *pOutTemp;
            pOutTemp++;
         }

         // dummy store of outSum to ensure that the compiler does not remove it.
         volatileSum = outSum;

         // run warm instruction cache test
         TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

         // Execute the super node
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         statusRefVsOpt = TI_compare_mem_roi2DStatic_float((void *) pOut, (void *) currPrm.staticOut, 0,
                                                           (double) powf(2, -10), numChannels, currPrm.dataSize,
                                                           numChannels * datasize, DSPLIB_sizeof(currPrm.dataType));

         /* the node inside the supernode is retuned at runtime: identity coefficients through kAll make the next
            graph run copy the input to the output. The cases run without smoothing (smoothing time 0), so the
            retune is applied at once */
         if (statusRefVsOpt == TI_TEST_KERNEL_PASS) {
            TISP::VirtualOp   *pNode   = (*mySuperNodeVec)[0]->getOpVec()[0].get();
            const size_t       numSets = (currPrm.enableNChCoeffs != 0U) ? numChannels : 1U;
            std::vector<float> identity(
                numSets * currPrm.numStages * DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS, 0.0F);
            for (size_t stageIdx = 0U; stageIdx < (numSets * currPrm.numStages); stageIdx++) {
               identity[stageIdx * DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS] = 1.0F;
            }
            TISP::DSPLIB::CascadeBiquadHighPrecisionTunableParams<float> all;
            all.pRawCoeffs = identity.data();
            all.bypassMode = 0U;
            TISP::ErrorCtxt setCtx;
            (void) pNode->setParams(static_cast<uint16_t>(TISP::DSPLIB::CascadeBiquadHighPrecisionParamId::kAll), &all,
                                    sizeof(all), setCtx);
            memset(pFilterVarBlock.get(), 0, stateBytes);
            TISP::execute::graph(mySuperNodeVec);
            statusRefVsOpt = setCtx.isSuccess()
                                 ? TI_compare_mem_roi2DStatic_float(
                                       (void *) pOut, (void *) currPrm.staticIn, 0, (double) powf(2, -10), numChannels,
                                       currPrm.dataSize, numChannels * datasize, DSPLIB_sizeof(currPrm.dataType))
                                 : TI_TEST_KERNEL_FAIL;
            if (statusRefVsOpt != TI_TEST_KERNEL_PASS) {
               printf("testNum %d: retune to identity coefficients inside the supernode failed\n", testNum);
            }
         }
         /* Set the 'fail' flag based on test vector comparison results */

         currentTestFail = ((statusRefVsOpt == TI_TEST_KERNEL_FAIL) || (currentTestFail == 1)) ? 1 : 0;

         fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

         pProfile[3 * tpi]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
         pProfile[3 * tpi + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
         pProfile[3 * tpi + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

         sprintf(desc, "%s generated input | Data size=%d, numChannels=%d, numStages=%d, enableNChCoeffs=%d",
                 testPatternString, currPrm.dataSize, currPrm.numChannels, currPrm.numStages, currPrm.enableNChCoeffs);

         // write to CSV, must happen prior to write to screen because
         // TI_profile_formula_add clears values in counters
         fprintf(fpOutputCSV, "TISP_cascadeBiquadHighPrecision_superNode, %d, %d, %lu, %d, %d\n", testNum,
                 currPrm.dataSize, archCycles, pProfile[3 * tpi + 1], !currentTestFail);

         TI_profile_add_test(testNum++, currPrm.dataSize * currPrm.numChannels, 0, 0, currentTestFail, desc);

         delete mySuperNodeVec;
         TISP::handleAllocator().reset();
         TISP::nodeAllocator().reset();
      }
      else {
         sprintf(desc, "Data size=%d, numChannels=%d, numStages=%d", currPrm.dataSize, currPrm.numChannels,
                 currPrm.numStages);
         TI_profile_skip_test(desc);
         // clear the counters between runs; normally handled by
         // TI_profile_add_test
         TI_profile_clear_run_stats();
      } // end of memory allocation successful
   }    // end idat test cases

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile) { return TISP_cascadeBiquadHighPrecision_superNode_d(&pProfile[0]); }

/* Main call for individual test projects */
#ifdef __cplusplus
extern "C" {
#endif
int test_main_d()
{
   int fail = 1;

   uint32_t profile[256 * 3] = {0};

   fail = test_main(&profile[0]);

#if !defined(NO_PRINTF)
   if (fail == 0)
      printf("Test Pass!\n");
   else
      printf("Test Fail!\n");

   for (int32_t caseIdx = 0; caseIdx < test_cases; caseIdx++) {
      printf("Test %4d: Cold Cycles = %8d, Warm Cycles = %8d, Warm Cycles WRB = "
             "%8d\n",
             caseIdx, profile[3 * caseIdx], profile[3 * caseIdx + 1], profile[3 * caseIdx + 2]);
   }
#endif
   return fail;
}

#ifdef __cplusplus
}
#endif
