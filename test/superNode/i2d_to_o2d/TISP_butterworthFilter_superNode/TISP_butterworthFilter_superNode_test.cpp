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
// include test data for this kernel
#include "TISP_butterworthFilter_superNode_idat.h"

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

/* The supernode streams 64-row blocks through the node: the node keeps its state buffer between blocks, so the filter
 * runs continuously over the whole signal, and a cutoff or type change leaves that state alone. */
constexpr size_t kBlockRows = 64U;

TISP::SuperNode::superNodeVec *TISP_butterworthFilter_createSuperNode(void            *pIn,
                                                                      void            *pOut,
                                                                      void            *pInputBlock,
                                                                      void            *pFilterVarBlock,
                                                                      void            *pCoeffs,
                                                                      void            *pRampState,
                                                                      void            *pOutputBlock,
                                                                      size_t           inputSize,
                                                                      size_t           numChannels,
                                                                      uint32_t         order,
                                                                      uint32_t         filterType,
                                                                      float            cutoff,
                                                                      float            sampleRate,
                                                                      uint32_t         biquadForm,
                                                                      float            smoothingTime,
                                                                      size_t           dataPitchIn,
                                                                      size_t           dataPitchOut,
                                                                      TISP::ErrorCtxt &errorCtx)
{
   TISP::DSPLIB::ButterworthFilterConfig config;
   config.order         = order;
   config.sampleRate    = sampleRate;
   config.biquadForm    = biquadForm;
   config.smoothingTime = smoothingTime;

   TISP::DSPLIB::ButterworthFilterTunableParams<float> defaultParams;
   defaultParams.cutoff     = cutoff;
   defaultParams.filterType = filterType;

   const size_t stateRows     = ((order + 1U) / 2U) * ((biquadForm == static_cast<uint32_t>(DSPLIB_BIQUAD_DF1))
                                                           ? static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF1)
                                                           : static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF2));
   const size_t coeffsSize    = TISP::DSPLIB::ButterworthFilter<float>::calcCoeffsSize(numChannels, config);
   const size_t rampStateSize = TISP::DSPLIB::ButterworthFilter<float>::calcRampStateSize(numChannels, config);

   const TISP::TISP_BufDesc2D inDesc  = {pInputBlock, TISP::Types::kFloat32, numChannels, kBlockRows, dataPitchIn, 1U};
   const TISP::TISP_BufDesc2D outDesc = {pOutputBlock, TISP::Types::kFloat32, numChannels,
                                         kBlockRows,   dataPitchOut,          1U};
   // [0] filter state, [1] coefficients, [2] ramp state (a direct form with smoothingTime > 0 only)
   const TISP::TISP_BufDesc2D stateDescs[3] = {
       {pFilterVarBlock, TISP::Types::kFloat32, numChannels, stateRows, numChannels * sizeof(float), 1U},
       {pCoeffs, TISP::Types::kFloat32, coeffsSize, 1U, coeffsSize * sizeof(float), 1U},
       {pRampState, TISP::Types::kFloat32, rampStateSize, 1U, rampStateSize * sizeof(float), 1U}};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};
   const TISP::TISP_BufDescList states  = {&stateDescs[0], (rampStateSize > 0U) ? 3U : 2U};

   auto k0 = std::make_unique<TISP::DSPLIB::ButterworthFilter<float>>(&inputs, &outputs, &states, &config,
                                                                      &defaultParams, "ButterworthFilter", 0, errorCtx);

   if (!errorCtx.isSuccess()) {
      printf("\nError creating ButterworthFilter<float> node: %s\n", errorCtx.getMessage());
      return nullptr;
   }

   auto myOpVec = std::make_unique<TISP::opVec>();

   myOpVec->push_back(std::move(k0));

   auto s0 = std::make_unique<TISP::SuperNode::I2dToO2d<float, float>>(
       std::move(myOpVec), (float *) pIn, (float *) pOut, (float *) pInputBlock, (float *) pOutputBlock, numChannels,
       inputSize, numChannels, kBlockRows, dataPitchIn, dataPitchOut, (TOTAL_DMA_CHANNELS));

   auto mySuperNodeVec = new TISP::SuperNode::superNodeVec();

   mySuperNodeVec->push_back(std::move(s0));

   return mySuperNodeVec;
}

int TISP_butterworthFilter_superNode_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t tpi;
   int32_t currentTestFail;
   int32_t fail = 0;

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;

   TISP_butterworthFilter_superNode_testParams_t *prm;
   TISP_butterworthFilter_superNode_testParams_t  currPrm;
   TISP_butterworthFilter_superNode_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_butterworthFilter_superNode");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_butterworthFilter_superNode.csv", "w+");
   fprintf(fpOutputCSV, "Kernel, Test ID, "
                        "Data size, Arch cycles, Loki "
                        "cycles, Loki/Arch cycles, Pass/Fail\n");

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

   /* every test case runs on every biquad form against the same float64 reference: DF2 with the test ID, high
    * precision with ID + 1000, DF1 with ID + 2000 and TDF2 with ID + 3000. */
   const uint32_t kForms[4] = {static_cast<uint32_t>(DSPLIB_BIQUAD_DF2), TISP::DSPLIB::kButterworthFormHighPrecision,
                               static_cast<uint32_t>(DSPLIB_BIQUAD_DF1), static_cast<uint32_t>(DSPLIB_BIQUAD_TDF2)};
   const int32_t  kIdOffsets[4] = {0, 1000, 2000, 3000};

   for (int32_t run = 0; run < (4 * test_cases); run++) {
      tpi                       = run % test_cases;
      const uint32_t biquadForm = kForms[run / test_cases];

      testNum = prm[tpi].testID + kIdOffsets[run / test_cases];
      currPrm = prm[tpi];

      int32_t status_ref_vs_opt = TI_TEST_KERNEL_FAIL;
      currentTestFail           = 0;

      const size_t inputSize    = currPrm.dataSize;
      const size_t dataPitchIn  = currPrm.dataPitchIn;
      const size_t dataPitchOut = currPrm.dataPitchOut;
      const size_t numChannels  = currPrm.numChannels;
      const size_t datasize     = sizeof(float);
      const size_t numStages    = (currPrm.order + 1U) / 2U;
      const size_t stateBytes =
          numStages *
          ((biquadForm == static_cast<uint32_t>(DSPLIB_BIQUAD_DF1)) ? static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF1)
                                                                    : static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF2)) *
          numChannels * datasize;

      TISP::DSPLIB::ButterworthFilterConfig config;
      config.order             = currPrm.order;
      config.biquadForm        = biquadForm;
      config.smoothingTime     = currPrm.smoothingTime;
      const size_t coeffsBytes = TISP::DSPLIB::ButterworthFilter<float>::calcCoeffsSize(numChannels, config) * datasize;
      const size_t rampStateBytes =
          TISP::DSPLIB::ButterworthFilter<float>::calcRampStateSize(numChannels, config) * datasize;

      size_t outputSize = inputSize * numChannels * datasize;

      /* 2x buffer allocation for ping-pong buffers except the state buffer */
      auto pInputBlock     = myL2Heap.allocate64ByteAligned<uint8_t>(2 * kBlockRows * numChannels * datasize);
      auto pFilterVarBlock = myL2Heap.allocate64ByteAligned<uint8_t>(stateBytes);
      auto pCoeffs         = myL2Heap.allocate64ByteAligned<uint8_t>(coeffsBytes + datasize);
      auto pRampState      = myL2Heap.allocate64ByteAligned<uint8_t>(rampStateBytes + datasize);
      auto pOutputBlock    = myL2Heap.allocate64ByteAligned<uint8_t>(2 * kBlockRows * numChannels * datasize);

      void *pOut = (void *) ddrBuffer;
      memset(pOut, 0, outputSize);

      /* Only run the test if the buffer allocations fit in the heap */
      if (pInputBlock.get() && pFilterVarBlock.get() && pCoeffs.get() && pRampState.get() && pOutputBlock.get() &&
          pOut) {

         TI_profile_start(TI_PROFILE_KERNEL_INIT);

         // initialize state values to 0
         memset(pFilterVarBlock.get(), 0, stateBytes);

         TISP::ErrorCtxt                errorCtx;
         TISP::SuperNode::superNodeVec *mySuperNodeVec = TISP_butterworthFilter_createSuperNode(
             (void *) currPrm.staticIn, pOut, pInputBlock.get(), pFilterVarBlock.get(), pCoeffs.get(), pRampState.get(),
             pOutputBlock.get(), inputSize, numChannels, currPrm.order, currPrm.filterType, currPrm.cutoff,
             currPrm.sampleRate, biquadForm, currPrm.smoothingTime, dataPitchIn, dataPitchOut, errorCtx);

         if (!errorCtx.isSuccess()) {
            printf("\nError creating supernode: %s\n", errorCtx.getMessage());
            currentTestFail = 1;
            fail            = 1;
            continue;
         }

         TI_profile_stop();

         TI_profile_start(TI_PROFILE_KERNEL_OPT);

         // Execute the super node
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         // compare the first run against the reference, before the timing runs below overwrite the output
         if (currPrm.staticOut != nullptr) {
            status_ref_vs_opt =
                TI_compare_mem_roi2DStatic_float((void *) pOut, (void *) currPrm.staticOut, 0, currPrm.tolerance,
                                                 numChannels, inputSize, numChannels * datasize, sizeof(float));
         }
         else {
            /* Set to pass since it wasn't supposed to run. */
            status_ref_vs_opt = TI_TEST_KERNEL_PASS;
         }

         // initialize state values to 0
         memset(pFilterVarBlock.get(), 0, stateBytes);

         /* The following for loop is to call kernel repeatedly so as to
          * train the branch predictor                                   */
         for (k = 0; k < NUM_REPS; k++) {

            TI_profile_clear_cycle_count_single(TI_PROFILE_KERNEL_OPT_WARM);

            TI_profile_start(TI_PROFILE_KERNEL_OPT_WARM);

            // Execute the super node
            TISP::execute::graph(mySuperNodeVec);

            TI_profile_stop();
         }

         // initialize state values to 0
         memset(pFilterVarBlock.get(), 0, stateBytes);

         // get output to L1D
         int16_t outSum   = 0;
         int8_t *pOutTemp = (int8_t *) pOut; // treat output as bytes to be data type agnostic
         for (k = 0; k < outputSize; k++) {
            outSum += *pOutTemp;
            pOutTemp++;
         }

         // dummy store of outSum to insurpOutTempe that the compiler does not remove it.
         volatileSum = outSum;

         // run warm instruction cache test
         TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

         // Execute the super node
         TISP::execute::graph(mySuperNodeVec);

         TI_profile_stop();

         /* Set the 'fail' flag based on test vector comparison results */

         currentTestFail = ((status_ref_vs_opt == TI_TEST_KERNEL_FAIL) || (currentTestFail == 1)) ? 1 : 0;

         fail = ((fail == 1) || (currentTestFail == 1)) ? 1 : 0;

         pProfile[3 * run]     = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT);
         pProfile[3 * run + 1] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARM);
         pProfile[3 * run + 2] = (int32_t) TI_profile_get_cycles(TI_PROFILE_KERNEL_OPT_WARMWRB);

         sprintf(desc, "%s generated input | biquadForm=%d, order=%d, filterType=%d, Data size=%d, numChannels=%d",
                 testPatternString, biquadForm, currPrm.order, currPrm.filterType, currPrm.dataSize,
                 currPrm.numChannels);

         // write to CSV, must happen prior to write to screen because
         // TI_profile_formula_add clears values in counters
         fprintf(fpOutputCSV,
                 "TISP_butterworthFilter_superNode, %d, %ld,"
                 "%lu, %lu, %.2f, %d\n",
                 testNum, inputSize, archCycles, cycles[TI_PROFILE_KERNEL_OPT_WARM], 0.0, !currentTestFail);

         TI_profile_add_test(testNum, currPrm.dataSize * currPrm.numChannels, 0, 0, currentTestFail, desc);

         delete mySuperNodeVec;
      }
      else {
         sprintf(desc, "Data size=%d, widthIn size=%d, heightIn size=%d", sizeof(float), currPrm.numChannels,
                 currPrm.dataSize);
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

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_butterworthFilter_superNode_d(&pProfile[0], 0);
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
   for (i = 0; i < (4 * test_cases); i++) {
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
