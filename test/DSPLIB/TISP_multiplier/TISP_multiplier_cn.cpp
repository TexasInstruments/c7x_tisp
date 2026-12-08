// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_multiplier_cn.h"
#include <dsplib.h>

namespace {

/* Element (channel c, sample n) of a buffer, for either layout */
template <typename T>
inline T at(const T *p, size_t stride, size_t c, size_t n, uint8_t isInterleave)
{
   return isInterleave ? p[n * stride + c] : p[c * stride + n];
}

template <typename T>
void multiplier_cn(void *const   *pIn,
                   void          *pOut,
                   size_t         numInputs,
                   const int32_t *inChannels,
                   const size_t  *inStride,
                   size_t         numSamples,
                   size_t         outChannels,
                   size_t         outStride,
                   uint8_t        oneChannelOutput,
                   uint8_t        isInterleave)
{
   T *out = static_cast<T *>(pOut);

   for (size_t n = 0; n < numSamples; n++) {
      if (oneChannelOutput) {
         /* product of every channel of every input */
         T acc = 1;
         for (size_t i = 0; i < numInputs; i++) {
            const T *in = static_cast<const T *>(pIn[i]);
            for (size_t c = 0; c < static_cast<size_t>(inChannels[i]); c++) {
               acc *= at<T>(in, inStride[i], c, n, isInterleave);
            }
         }
         (isInterleave ? out[n * outStride] : out[n]) = acc;
      }
      else {
         for (size_t c = 0; c < outChannels; c++) {
            T acc = 1;
            for (size_t i = 0; i < numInputs; i++) {
               const T *in = static_cast<const T *>(pIn[i]);
               /* AGC: a mono first input scales every channel of the second input */
               size_t ch = (inChannels[i] == 1) ? 0 : c;
               acc *= at<T>(in, inStride[i], ch, n, isInterleave);
            }
            (isInterleave ? out[n * outStride + c] : out[c * outStride + n]) = acc;
         }
      }
   }
}

} // namespace

void TISP_multiplier_cn(void *const   *pIn,
                        void          *pOut,
                        uint32_t       dataType,
                        size_t         numInputs,
                        const int32_t *inChannels,
                        const size_t  *inStrideElements,
                        size_t         numSamples,
                        size_t         outChannels,
                        size_t         outStrideElements,
                        uint8_t        oneChannelOutput,
                        uint8_t        isInterleave)
{
   if (dataType == DSPLIB_FLOAT32) {
      multiplier_cn<float>(pIn, pOut, numInputs, inChannels, inStrideElements, numSamples, outChannels,
                           outStrideElements, oneChannelOutput, isInterleave);
   }
   else if (dataType == DSPLIB_FLOAT64) {
      multiplier_cn<double>(pIn, pOut, numInputs, inChannels, inStrideElements, numSamples, outChannels,
                            outStrideElements, oneChannelOutput, isInterleave);
   }
}
