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

#include <cmath>
#include <limits>

// include test data for this kernel
#include "TISP_numericExceptionHandler_cn.h"
#include "TISP_numericExceptionHandler_idat.h"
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
std::unique_ptr<TISP::VirtualOp> TISP_numericExceptionHandler_createNode(void            *pIn,
                                                                         void            *pOut,
                                                                         double           replaceValue,
                                                                         size_t           widthIn,
                                                                         size_t           heightIn,
                                                                         size_t           strideIn,
                                                                         size_t           strideOut,
                                                                         TISP::ErrorCtxt &errorCtx)
{
   const TISP::TISP_BufDesc2D inDesc  = {pIn, TISP::ElementDType<T>::value, widthIn, heightIn, strideIn, 0U};
   const TISP::TISP_BufDesc2D outDesc = {pOut, TISP::ElementDType<T>::value, widthIn, heightIn, strideOut, 0U};

   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   TISP::AUDIOLIB::NumericExceptionHandlerTunableParams<T> defaultParams;
   defaultParams.replaceValue = static_cast<T>(replaceValue);

   auto node = std::make_unique<TISP::AUDIOLIB::NumericExceptionHandler<T>>(&inputs, &outputs, &defaultParams,
                                                                            "NumericExceptionHandler", 0, errorCtx);

   // exercise the runtime update path: re-apply the same tunable params
   if (errorCtx.isSuccess()) {
      node->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NumericExceptionHandlerParamId::kAll), &defaultParams,
                      sizeof(defaultParams), errorCtx);
   }

   return node;
}

std::unique_ptr<TISP::VirtualOp> TISP_numericExceptionHandler_createKernelObject(void            *pIn,
                                                                                 void            *pOut,
                                                                                 double           replaceValue,
                                                                                 size_t           widthIn,
                                                                                 size_t           heightIn,
                                                                                 size_t           strideIn,
                                                                                 size_t           strideOut,
                                                                                 uint32_t         dataType,
                                                                                 TISP::ErrorCtxt &errorCtx)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      return TISP_numericExceptionHandler_createNode<float>(pIn, pOut, replaceValue, widthIn, heightIn, strideIn,
                                                            strideOut, errorCtx);
   }
   else if (dataType == AUDIOLIB_FLOAT64) {
      return TISP_numericExceptionHandler_createNode<double>(pIn, pOut, replaceValue, widthIn, heightIn, strideIn,
                                                             strideOut, errorCtx);
   }
   else {
      errorCtx.setInvalidParameterError("TISP_numericExceptionHandler_createKernelObject",
                                        "unsupported data type for NumericExceptionHandler kernel");
      return nullptr;
   }
}

/* Every setParams/getParams call below must be rejected; the replace value must stay untouched. */
template <typename T> static int32_t TISP_numericExceptionHandler_negativeTests(const char *typeName)
{
   using Node   = TISP::AUDIOLIB::NumericExceptionHandler<T>;
   using Params = TISP::AUDIOLIB::NumericExceptionHandlerTunableParams<T>;
   using Id     = TISP::AUDIOLIB::NumericExceptionHandlerParamId;

   alignas(64) static T bufIn[64];
   alignas(64) static T bufOut[64];

   const TISP::TISP_BufDesc2D   inDesc  = {bufIn, TISP::ElementDType<T>::value, 16U, 2U, 16U * sizeof(T), 0U};
   const TISP::TISP_BufDesc2D   outDesc = {bufOut, TISP::ElementDType<T>::value, 16U, 2U, 16U * sizeof(T), 0U};
   const TISP::TISP_BufDescList inputs  = {&inDesc, 1U};
   const TISP::TISP_BufDescList outputs = {&outDesc, 1U};

   int32_t failures = 0;
   auto    expect   = [&](bool cond, const char *what) {
      if (!cond) {
         printf("Negative test failed (%s): %s\n", typeName, what);
         failures++;
      }
   };

   const T nanV = std::numeric_limits<T>::quiet_NaN();
   const T infV = std::numeric_limits<T>::infinity();

   // constructor: non-finite default and null default
   {
      Params bad;
      bad.replaceValue = nanV;
      TISP::ErrorCtxt ctx;
      Node            n(&inputs, &outputs, &bad, "NegNode", 0, ctx);
      expect(!ctx.isSuccess(), "constructor accepted a NaN replaceValue");
      TISP::ErrorCtxt ctx2;
      Node            n2(&inputs, &outputs, nullptr, "NegNode", 0, ctx2);
      expect(!ctx2.isSuccess(), "constructor accepted null default params");
   }

   Params good;
   good.replaceValue = static_cast<T>(3);
   TISP::ErrorCtxt ctx0;
   Node            node(&inputs, &outputs, &good, "NegNode", 0, ctx0);
   expect(ctx0.isSuccess(), "valid node was not created");

   auto setP = [&](uint16_t id, void *v, size_t sz) {
      TISP::ErrorCtxt c;
      return node.setParams(id, v, sz, c);
   };
   auto getP = [&](uint16_t id, void *v, size_t *sz) {
      TISP::ErrorCtxt c;
      return node.getParams(id, v, sz, c);
   };
   const uint16_t kRv   = static_cast<uint16_t>(Id::kReplaceValue);
   const uint16_t kCnt  = static_cast<uint16_t>(Id::kReplacedCount);
   const uint16_t kRst  = static_cast<uint16_t>(Id::kResetCounts);
   const uint16_t kAll  = static_cast<uint16_t>(Id::kAll);
   const uint16_t kHole = 4U; // first ID past kAll

   // setParams
   T      v    = nanV;
   Params pAll = good;
   expect(!setP(kRv, &v, sizeof(v)), "set kReplaceValue = NaN");
   v = infV;
   expect(!setP(kRv, &v, sizeof(v)), "set kReplaceValue = +Inf");
   v = -infV;
   expect(!setP(kRv, &v, sizeof(v)), "set kReplaceValue = -Inf");
   pAll.replaceValue = nanV;
   expect(!setP(kAll, &pAll, sizeof(pAll)), "set kAll with NaN");
   v = static_cast<T>(1);
   expect(!setP(kRv, nullptr, sizeof(v)), "set kReplaceValue with null value");
   expect(!setP(kRv, &v, sizeof(v) - 1U), "set kReplaceValue with short size");
   expect(!setP(kAll, &v, sizeof(Params) - 1U), "set kAll with short size");
   expect(!setP(kRst, nullptr, sizeof(uint32_t)), "set kResetCounts with null value");
   expect(!setP(kRst, &v, 0U), "set kResetCounts with zero size");
   uint32_t cnt = 0U;
   expect(!setP(kCnt, &cnt, sizeof(cnt)), "set read-only kReplacedCount");
   expect(!setP(kHole, &v, sizeof(v)), "set unused ID 4");
   expect(!setP(99U, &v, sizeof(v)), "set out-of-range ID");

   // getParams
   size_t sz = sizeof(uint32_t);
   expect(!getP(kCnt, &cnt, nullptr), "get with null size");
   expect(!getP(kCnt, nullptr, &sz), "get kReplacedCount with null value");
   sz = sizeof(uint32_t) - 1U;
   expect(!getP(kCnt, &cnt, &sz), "get kReplacedCount with short size");
   sz = sizeof(T) - 1U;
   expect(!getP(kRv, &v, &sz), "get kReplaceValue with short size");
   sz = sizeof(Params) - 1U;
   expect(!getP(kAll, &pAll, &sz), "get kAll with short size");
   sz = sizeof(uint32_t);
   expect(!getP(kRst, &cnt, &sz), "get set-only kResetCounts");
   expect(!getP(kHole, &cnt, &sz), "get unused ID 4");
   expect(!getP(99U, &cnt, &sz), "get out-of-range ID");

   // none of the rejected calls may have changed the replace value
   T cur = static_cast<T>(0);
   sz    = sizeof(cur);
   expect(getP(kRv, &cur, &sz) && (cur == static_cast<T>(3)), "replace value changed by a rejected call");

   // positive control: a valid update still works
   v = static_cast<T>(-2);
   expect(setP(kRv, &v, sizeof(v)), "valid kReplaceValue update rejected");
   Params outAll;
   sz = sizeof(outAll);
   expect(getP(kAll, &outAll, &sz) && (sz == sizeof(Params)) && (outAll.replaceValue == v), "kAll read-back mismatch");

   return failures;
}

int TISP_numericExceptionHandler_d(uint32_t *pProfile, uint8_t LevelOfFeedback)
{
   int32_t  tpi;
   int32_t  currentTestFail;
   int32_t  fail = 0;
   uint32_t repCount;
   uint32_t numReps;
   uint32_t one = 1, repOpt = 0;
   size_t   cSz = sizeof(uint32_t);

   uint32_t k = 0;
   uint32_t testNum;
   uint64_t archCycles = 0;
   uint64_t estCycles  = 0;

   TISP_numericExceptionHandler_testParams_t *prm;
   TISP_numericExceptionHandler_testParams_t  currPrm;
   TISP_numericExceptionHandler_getTestParams(&prm, &test_cases);

   TI_profile_init("TISP_numericExceptionHandler");

   // file IO for benchmarking
   FILE *fpOutputCSV = fopen("TISP_numericExceptionHandler.csv", "w");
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

         currentTestFail          = 0;
         size_t dataSize          = AUDIOLIB_sizeof(currPrm.dataType);
         size_t strideIn          = currPrm.strideInElements;
         size_t strideOut         = currPrm.strideOutElements;
         size_t numBlocks         = currPrm.numBlocks;
         size_t widthIn           = currPrm.widthIn;
         size_t heightIn          = currPrm.heightIn;
         size_t inputSize         = numBlocks * heightIn * strideIn;
         size_t outputSize        = numBlocks * heightIn * strideOut;
         size_t strideInElements  = strideIn / dataSize;
         size_t strideOutElements = strideOut / dataSize;

         auto pIn  = myL2Heap.allocate64ByteAligned<uint8_t>(inputSize);
         auto pOut = myL2Heap.allocate64ByteAligned<uint8_t>(outputSize);

         void *pOutCn = (void *) ddrBuffer;

         bool ddrFits = (outputSize <= sizeof(ddrBuffer));

         /* Only run the test if the buffer allocations fit in the heap and DDR */
         if (pIn.get() && pOut.get() && pOutCn && ddrFits) {
            memset(pOutCn, 0, outputSize);

            for (size_t n = 0; n < numBlocks; n++) {
               // fill input buffer
               TI_fillBuffer_float(prm[tpi].testPattern, 0, pIn.get() + n * heightIn * strideIn,
                                   prm[tpi].staticIn0 + n * heightIn * widthIn * dataSize, widthIn, heightIn, strideIn,
                                   dataSize, testPatternString);
            }

            TI_profile_start(TI_PROFILE_KERNEL_INIT);

            TISP::ErrorCtxt errorCtx;
            auto k0 = TISP_numericExceptionHandler_createKernelObject(pIn.get(), pOut.get(), currPrm.replaceValue,
                                                                      widthIn, heightIn, strideIn, strideOut,
                                                                      currPrm.dataType, errorCtx);

            if (!errorCtx.isSuccess()) {
               printf("\nError creating kernel: %s\n", errorCtx.getMessage());
               return -1;
            }

            TI_profile_stop();

            k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NumericExceptionHandlerParamId::kResetCounts), &one,
                          sizeof(one), errorCtx);

            // initialize set function parameters
            TISP::SetAddr_t     kAddr;
            TISP::SetAddrMode_t kAddrMode;

            for (size_t n = 0; n < numBlocks; n++) {
               // set address for block to process
               kAddrMode    = TISP::kAddrModeInOut;
               kAddr.src[0] = (uint8_t *) pIn.get() + n * heightIn * strideIn;
               kAddr.dst[0] = (uint8_t *) pOut.get() + n * heightIn * strideOut;

               k0->setAddr(kAddr, kAddrMode);

               TI_profile_start(TI_PROFILE_KERNEL_OPT);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            /* The following for loop is to call kernel repeatedly so as to
             * train the branch predictor                                   */
            for (k = 0; k < NUM_REPS; k++) {

               k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NumericExceptionHandlerParamId::kResetCounts), &one,
                             sizeof(one), errorCtx);

               for (size_t n = 0; n < numBlocks; n++) {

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

            k0->setParams(static_cast<uint16_t>(TISP::AUDIOLIB::NumericExceptionHandlerParamId::kResetCounts), &one,
                          sizeof(one), errorCtx);

            for (size_t n = 0; n < numBlocks; n++) {

               // set address for block to process
               kAddrMode    = TISP::kAddrModeInOut;
               kAddr.src[0] = (uint8_t *) pIn.get() + n * heightIn * strideIn;
               kAddr.dst[0] = (uint8_t *) pOut.get() + n * heightIn * strideOut;
               k0->setAddr(kAddr, kAddrMode);

               // run warm instruction cache test
               TI_profile_start(TI_PROFILE_KERNEL_OPT_WARMWRB);

               // Execute the kernel
               k0->exec();

               TI_profile_stop();
            }

            outputSize = widthIn;

            // counters accumulate over every exec above: clear, then run one verification pass over all blocks
            uint32_t repCn = 0;

            for (size_t n = 0; n < numBlocks; n++) {
               AUDIOLIB_numericExceptionHandler_cn(
                   pIn.get() + n * heightIn * strideIn, pOutCn + n * heightIn * strideOut, currPrm.dataType,
                   currPrm.replaceValue, widthIn, heightIn, strideInElements, strideOutElements, &repCn);
            }

            k0->getParams(static_cast<uint16_t>(TISP::AUDIOLIB::NumericExceptionHandlerParamId::kReplacedCount),
                          &repOpt, &cSz, errorCtx);

            const bool countsOk = errorCtx.isSuccess() && (repOpt == repCn) && (repOpt == currPrm.refReplacedCount);
            if (!countsOk) {
               printf("Test %u: replaced count opt = %u, cn = %u, ref = %u\n", testNum, repOpt, repCn,
                      currPrm.refReplacedCount);
            }

            status_nat_vs_opt = countsOk ? TI_TEST_KERNEL_PASS : TI_TEST_KERNEL_FAIL;
            for (size_t n = 0; n < numBlocks; n++) {
               status_nat_vs_opt &= TI_compare_mem_2D_float(
                   (void *) pOut.get() + n * heightIn * strideOut, (void *) pOutCn + n * heightIn * strideOut, 0.001,
                   (double) powf(2, -10), widthIn, heightIn, strideOut, dataSize);
            }

            comparisonDone = 1;
            if (currPrm.staticOut != nullptr) {
               status_ref_vs_opt = TI_TEST_KERNEL_PASS;
               for (size_t n = 0; n < numBlocks; n++) {
                  status_ref_vs_opt &= TI_compare_mem_2DDualStride_float(
                      (void *) pOut.get() + n * heightIn * strideOut,
                      (void *) currPrm.staticOut + n * widthIn * heightIn * dataSize, 0.001, (double) powf(2, -10),
                      widthIn, heightIn, strideOut, widthIn * dataSize, dataSize);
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
                    "TISP_numericExceptionHandler, %d, %d,  "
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
      } // end repetitions
   } // end idat test cases

   // Run last so these rows follow the idat cases; IDs 100+ stay clear of them (0..99)
   {
      char    negDesc[64];
      int32_t negFail[2];
      negFail[0] = TISP_numericExceptionHandler_negativeTests<float>("float") != 0 ? 1 : 0;
      negFail[1] = TISP_numericExceptionHandler_negativeTests<double>("double") != 0 ? 1 : 0;
      for (uint32_t i = 0; i < 2U; i++) {
         sprintf(negDesc, "setParams/getParams negative tests | Data size=%d", (i == 0U) ? 4 : 8);
         fprintf(fpOutputCSV, "TISP_numericExceptionHandler, %u, negative, 0, 0, 0, 0, 0.00, %d\n", 100U + i,
                 !negFail[i]);
         TI_profile_add_test(100U + i, 0, 0, 0, negFail[i], negDesc);
         fail = ((fail == 1) || (negFail[i] == 1)) ? 1 : 0;
      }
      TISP::handleAllocator().reset();
      TISP::nodeAllocator().reset();
   }

   /* Close results CSV */
   fclose(fpOutputCSV);

   return fail;
}

int test_main(uint32_t *pProfile)
{
#if !defined(_HOST_BUILD)
   printf("_HOST_BUILD is defined.\n");
#endif
   return TISP_numericExceptionHandler_d(&pProfile[0], 0);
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
