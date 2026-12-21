// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_sampleMultiplexer_cn.h"
#include <audiolib.h>
#include <cstdint>

template <typename T>
void sampleMultiplexer_cn_impl(void         **pIn,
                               const int32_t *pCtrl,
                               void          *pOut,
                               uint32_t       numInputs,
                               uint32_t       numChannels,
                               uint32_t       numSamples,
                               uint32_t       strideInElements,
                               uint32_t       strideOutElements)
{
   T *pOutLocal = static_cast<T *>(pOut);

   for (uint32_t s = 0; s < numSamples; s++) {
      // the control picks the signal, clamped to 0 .. numInputs - 1
      int32_t k = pCtrl[s];
      if (k < 0) {
         k = 0;
      }
      if (k > (int32_t) (numInputs - 1U)) {
         k = (int32_t) (numInputs - 1U);
      }
      const T *pInLocal = static_cast<const T *>(pIn[k]);

      for (uint32_t c = 0; c < numChannels; c++) {
         pOutLocal[c * strideOutElements + s] = pInLocal[c * strideInElements + s];
      }
   }
}

void AUDIOLIB_sampleMultiplexer_cn(void         **pIn,
                                   const int32_t *pCtrl,
                                   void          *pOut,
                                   uint32_t       dataType,
                                   uint32_t       numInputs,
                                   uint32_t       numChannels,
                                   uint32_t       numSamples,
                                   uint32_t       strideInElements,
                                   uint32_t       strideOutElements)
{
   if (dataType == AUDIOLIB_FLOAT32) {
      sampleMultiplexer_cn_impl<float>(pIn, pCtrl, pOut, numInputs, numChannels, numSamples, strideInElements,
                                       strideOutElements);
   }
   else if (dataType == AUDIOLIB_FLOAT64) {
      sampleMultiplexer_cn_impl<double>(pIn, pCtrl, pOut, numInputs, numChannels, numSamples, strideInElements,
                                        strideOutElements);
   }
}
