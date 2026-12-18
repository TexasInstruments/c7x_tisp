// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_blockSizeConverter_cn.h"
#include <dsplib.h>

template <typename dataType>
void DSPLIB_blockSizeConverter_exec_cn(void    *pIn,
                                       void    *pOut,
                                       void    *pOverlap,
                                       size_t   numChannels,
                                       size_t   inSamples,
                                       size_t   outSamples,
                                       size_t   strideIn,
                                       size_t   strideOut,
                                       uint32_t isInterleave)
{
   /* Typecast void pointers to respective data type */
   dataType *pInLocal      = (dataType *) pIn;
   dataType *pOutLocal     = (dataType *) pOut;
   dataType *pOverlapLocal = (dataType *) pOverlap;

   // element steps between channels and between samples of each buffer
   size_t inChStep    = (isInterleave == 1U) ? 1 : strideIn;
   size_t inSampStep  = (isInterleave == 1U) ? strideIn : 1;
   size_t outChStep   = (isInterleave == 1U) ? 1 : strideOut;
   size_t outSampStep = (isInterleave == 1U) ? strideOut : 1;

   size_t overlap = outSamples - inSamples;

   for (size_t ch = 0; ch < numChannels; ch++) {
      // rows of the overlap, oldest sample first
      dataType *pKept = pOverlapLocal + ch * overlap;
      for (size_t n = 0; n < overlap; n++) {
         pOutLocal[ch * outChStep + n * outSampStep] = pKept[n];
      }
      for (size_t n = 0; n < inSamples; n++) {
         pOutLocal[ch * outChStep + (overlap + n) * outSampStep] = pInLocal[ch * inChStep + n * inSampStep];
      }
      for (size_t n = 0; n < overlap; n++) {
         pKept[n] = pOutLocal[ch * outChStep + (inSamples + n) * outSampStep];
      }
   }
   return;
}

void DSPLIB_blockSizeConverter_cn(void    *pIn,
                                  void    *pOut,
                                  void    *pOverlap,
                                  uint32_t dataType,
                                  size_t   numChannels,
                                  size_t   inSamples,
                                  size_t   outSamples,
                                  size_t   strideIn,
                                  size_t   strideOut,
                                  uint32_t isInterleave)
{
   if (dataType == DSPLIB_INT8) {
      DSPLIB_blockSizeConverter_exec_cn<int8_t>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                                strideOut, isInterleave);
   }
   else if (dataType == DSPLIB_UINT8) {
      DSPLIB_blockSizeConverter_exec_cn<uint8_t>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                                 strideOut, isInterleave);
   }
   else if (dataType == DSPLIB_INT16) {
      DSPLIB_blockSizeConverter_exec_cn<int16_t>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                                 strideOut, isInterleave);
   }
   else if (dataType == DSPLIB_UINT16) {
      DSPLIB_blockSizeConverter_exec_cn<uint16_t>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                                  strideOut, isInterleave);
   }
   else if (dataType == DSPLIB_INT32) {
      DSPLIB_blockSizeConverter_exec_cn<int32_t>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                                 strideOut, isInterleave);
   }
   else if (dataType == DSPLIB_UINT32) {
      DSPLIB_blockSizeConverter_exec_cn<uint32_t>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                                  strideOut, isInterleave);
   }
   else if (dataType == DSPLIB_INT64) {
      DSPLIB_blockSizeConverter_exec_cn<int64_t>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                                 strideOut, isInterleave);
   }
   else if (dataType == DSPLIB_UINT64) {
      DSPLIB_blockSizeConverter_exec_cn<uint64_t>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                                  strideOut, isInterleave);
   }
   else if (dataType == DSPLIB_FLOAT32) {
      DSPLIB_blockSizeConverter_exec_cn<float>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                               strideOut, isInterleave);
   }
   else if (dataType == DSPLIB_FLOAT64) {
      DSPLIB_blockSizeConverter_exec_cn<double>(pIn, pOut, pOverlap, numChannels, inSamples, outSamples, strideIn,
                                                strideOut, isInterleave);
   }
}
