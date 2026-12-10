// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_sampleAndHold_cn.h"
#include <dsplib.h>

template <typename dataType, typename trigType>
void DSPLIB_sampleAndHold_exec_cn(void    *pIn,
                                  void    *pTrig,
                                  void    *pOut,
                                  void    *pHeld,
                                  size_t   numChannels,
                                  size_t   numSamples,
                                  size_t   trigChannels,
                                  size_t   trigSamples,
                                  size_t   strideIn,
                                  size_t   strideTrig,
                                  size_t   strideOut,
                                  uint32_t isInterleave)
{
   /* Typecast void pointers to respective data type */
   dataType *pInLocal   = (dataType *) pIn;
   trigType *pTrigLocal = (trigType *) pTrig;
   dataType *pOutLocal  = (dataType *) pOut;
   dataType *pHeldLocal = (dataType *) pHeld;

   // element steps between channels and between samples of each buffer
   size_t inChStep    = (isInterleave == 1U) ? 1 : strideIn;
   size_t inSampStep  = (isInterleave == 1U) ? strideIn : 1;
   size_t outChStep   = (isInterleave == 1U) ? 1 : strideOut;
   size_t outSampStep = (isInterleave == 1U) ? strideOut : 1;

   // a trigger with a single channel or a single sample is reused through a step of 0
   size_t trigChStep   = (trigChannels == 1U) ? 0 : ((isInterleave == 1U) ? 1 : strideTrig);
   size_t trigSampStep = (trigSamples == 1U) ? 0 : ((isInterleave == 1U) ? strideTrig : 1);

   for (size_t ch = 0; ch < numChannels; ch++) {
      dataType held = pHeldLocal[ch];
      for (size_t n = 0; n < numSamples; n++) {
         if (pTrigLocal[ch * trigChStep + n * trigSampStep] != 0) {
            held = pInLocal[ch * inChStep + n * inSampStep];
         }
         pOutLocal[ch * outChStep + n * outSampStep] = held;
      }
      pHeldLocal[ch] = held;
   }
   return;
}

void DSPLIB_sampleAndHold_cn(void    *pIn,
                             void    *pTrig,
                             void    *pOut,
                             void    *pHeld,
                             uint32_t data_type,
                             size_t   numChannels,
                             size_t   numSamples,
                             size_t   trigChannels,
                             size_t   trigSamples,
                             size_t   strideIn,
                             size_t   strideTrig,
                             size_t   strideOut,
                             uint32_t isInterleave)
{
   if (data_type == DSPLIB_INT8) {
      DSPLIB_sampleAndHold_exec_cn<int8_t, int8_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                   trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
   else if (data_type == DSPLIB_UINT8) {
      DSPLIB_sampleAndHold_exec_cn<uint8_t, uint8_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                     trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
   else if (data_type == DSPLIB_INT16) {
      DSPLIB_sampleAndHold_exec_cn<int16_t, int16_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                     trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
   else if (data_type == DSPLIB_UINT16) {
      DSPLIB_sampleAndHold_exec_cn<uint16_t, uint16_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                       trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
   else if (data_type == DSPLIB_INT32) {
      DSPLIB_sampleAndHold_exec_cn<int32_t, int32_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                     trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
   else if (data_type == DSPLIB_UINT32) {
      DSPLIB_sampleAndHold_exec_cn<uint32_t, uint32_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                       trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
   else if (data_type == DSPLIB_INT64) {
      DSPLIB_sampleAndHold_exec_cn<int64_t, int64_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                     trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
   else if (data_type == DSPLIB_UINT64) {
      DSPLIB_sampleAndHold_exec_cn<uint64_t, uint64_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                       trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
   else if (data_type == DSPLIB_FLOAT32) {
      DSPLIB_sampleAndHold_exec_cn<float, int32_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                   trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
   else if (data_type == DSPLIB_FLOAT64) {
      DSPLIB_sampleAndHold_exec_cn<double, int64_t>(pIn, pTrig, pOut, pHeld, numChannels, numSamples, trigChannels,
                                                    trigSamples, strideIn, strideTrig, strideOut, isInterleave);
   }
}
