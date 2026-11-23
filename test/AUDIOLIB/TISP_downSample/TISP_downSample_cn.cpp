// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_downSample_cn.h"
#include <audiolib.h>

template <typename dataType>
static void AUDIOLIB_downSample_exec_cn(void    *pIn,
                                        void    *pOut,
                                        uint32_t downSampleRatio,
                                        uint32_t phase,
                                        uint32_t isInterleave,
                                        size_t   inSamples,
                                        size_t   inChannels,
                                        size_t   strideIn,
                                        size_t   strideOut)
{
   const dataType *pInLocal  = (const dataType *) pIn;
   dataType       *pOutLocal = (dataType *) pOut;

   if (isInterleave == 0U) {
      /* planar: rows = channels, columns = samples; keep every downSampleRatio-th column from `phase` */
      for (size_t m = 0; m < inChannels; m++) {
         size_t k = 0;
         for (size_t n = phase; n < inSamples; n += downSampleRatio) {
            pOutLocal[m * strideOut + k] = pInLocal[m * strideIn + n];
            k++;
         }
      }
   }
   else {
      /* interleaved: rows = samples, columns = channels; keep every downSampleRatio-th row from `phase` */
      size_t k = 0;
      for (size_t r = phase; r < inSamples; r += downSampleRatio) {
         for (size_t c = 0; c < inChannels; c++) {
            pOutLocal[k * strideOut + c] = pInLocal[r * strideIn + c];
         }
         k++;
      }
   }
}

void AUDIOLIB_downSample_cn(void    *pIn,
                            void    *pOut,
                            uint32_t data_type,
                            uint32_t downSampleRatio,
                            uint32_t phase,
                            uint32_t isInterleave,
                            size_t   inSamples,
                            size_t   inChannels,
                            size_t   strideIn,
                            size_t   strideOut)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_downSample_exec_cn<float>(pIn, pOut, downSampleRatio, phase, isInterleave, inSamples, inChannels,
                                         strideIn, strideOut);
   }
   else if (data_type == AUDIOLIB_FLOAT64) {
      AUDIOLIB_downSample_exec_cn<double>(pIn, pOut, downSampleRatio, phase, isInterleave, inSamples, inChannels,
                                          strideIn, strideOut);
   }
}
