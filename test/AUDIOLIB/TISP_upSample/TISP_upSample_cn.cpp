// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_upSample_cn.h"
#include <audiolib.h>

template <typename dataType>
static void AUDIOLIB_upSample_exec_cn(void    *pIn,
                                      void    *pOut,
                                      uint32_t upSampleRatio,
                                      uint32_t phase,
                                      uint32_t isInterleave,
                                      size_t   inSamples,
                                      size_t   inChannels,
                                      size_t   strideIn,
                                      size_t   strideOut)
{
   const dataType *pInLocal   = (const dataType *) pIn;
   dataType       *pOutLocal  = (dataType *) pOut;
   const size_t    outSamples = upSampleRatio * inSamples;

   if (isInterleave == 0U) {
      /* planar: rows = channels, columns = samples */
      for (size_t m = 0; m < inChannels; m++) {
         for (size_t n = 0; n < outSamples; n++) {
            pOutLocal[m * strideOut + n] = (dataType) 0;
         }
         for (size_t k = 0; k < inSamples; k++) {
            pOutLocal[m * strideOut + phase + k * upSampleRatio] = pInLocal[m * strideIn + k];
         }
      }
   }
   else {
      /* interleaved: rows = samples, columns = channels */
      for (size_t r = 0; r < outSamples; r++) {
         for (size_t c = 0; c < inChannels; c++) {
            pOutLocal[r * strideOut + c] = (dataType) 0;
         }
      }
      for (size_t k = 0; k < inSamples; k++) {
         const size_t outRow = phase + k * upSampleRatio;
         for (size_t c = 0; c < inChannels; c++) {
            pOutLocal[outRow * strideOut + c] = pInLocal[k * strideIn + c];
         }
      }
   }
}

void AUDIOLIB_upSample_cn(void    *pIn,
                          void    *pOut,
                          uint32_t data_type,
                          uint32_t upSampleRatio,
                          uint32_t phase,
                          uint32_t isInterleave,
                          size_t   inSamples,
                          size_t   inChannels,
                          size_t   strideIn,
                          size_t   strideOut)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_upSample_exec_cn<float>(pIn, pOut, upSampleRatio, phase, isInterleave, inSamples, inChannels, strideIn,
                                       strideOut);
   }
   else if (data_type == AUDIOLIB_FLOAT64) {
      AUDIOLIB_upSample_exec_cn<double>(pIn, pOut, upSampleRatio, phase, isInterleave, inSamples, inChannels, strideIn,
                                        strideOut);
   }
}
