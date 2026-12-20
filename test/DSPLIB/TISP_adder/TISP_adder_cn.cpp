// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_adder_cn.h"
#include <dsplib.h>
#include <type_traits>

namespace {

/* Floats accumulate in double to match the Python golden model; integers wrap in T like the kernel */
template <typename T> using Acc = typename std::conditional<std::is_floating_point<T>::value, double, T>::type;

/* Element (channel c, sample n) of a buffer, for either layout */
template <typename T> inline T at(const T *p, size_t stride, size_t c, size_t n, uint8_t isInterleave)
{
   return isInterleave ? p[n * stride + c] : p[c * stride + n];
}

template <typename T>
void adder_cn(void *const   *pIn,
              void          *pOut,
              size_t         numInputs,
              const int32_t *inChannels,
              const size_t  *inStride,
              size_t         numSamples,
              size_t         outChannels,
              size_t         outStride,
              uint8_t        oneChannelOutput,
              uint8_t        oneValueOutput,
              uint8_t        isInterleave)
{
   T *out = static_cast<T *>(pOut);

   if (oneValueOutput) {
      Acc<T> acc = 0;
      for (size_t i = 0; i < numInputs; i++) {
         const T *in = static_cast<const T *>(pIn[i]);
         for (size_t c = 0; c < static_cast<size_t>(inChannels[i]); c++) {
            for (size_t n = 0; n < numSamples; n++) {
               acc = static_cast<Acc<T>>(acc + at<T>(in, inStride[i], c, n, isInterleave));
            }
         }
      }
      out[0] = static_cast<T>(acc);
      return;
   }

   for (size_t n = 0; n < numSamples; n++) {
      if (oneChannelOutput) {
         Acc<T> acc = 0;
         for (size_t i = 0; i < numInputs; i++) {
            const T *in = static_cast<const T *>(pIn[i]);
            for (size_t c = 0; c < static_cast<size_t>(inChannels[i]); c++) {
               acc = static_cast<Acc<T>>(acc + at<T>(in, inStride[i], c, n, isInterleave));
            }
         }
         (isInterleave ? out[n * outStride] : out[n]) = static_cast<T>(acc);
      }
      else {
         for (size_t c = 0; c < outChannels; c++) {
            Acc<T> acc = 0;
            for (size_t i = 0; i < numInputs; i++) {
               const T *in = static_cast<const T *>(pIn[i]);
               acc         = static_cast<Acc<T>>(acc + at<T>(in, inStride[i], c, n, isInterleave));
            }
            (isInterleave ? out[n * outStride + c] : out[c * outStride + n]) = static_cast<T>(acc);
         }
      }
   }
}

} // namespace

void TISP_adder_cn(void *const   *pIn,
                   void          *pOut,
                   uint32_t       dataType,
                   size_t         numInputs,
                   const int32_t *inChannels,
                   const size_t  *inStrideElements,
                   size_t         numSamples,
                   size_t         outChannels,
                   size_t         outStrideElements,
                   uint8_t        oneChannelOutput,
                   uint8_t        oneValueOutput,
                   uint8_t        isInterleave)
{
#define TISP_ADDER_CN_CASE(DSPLIB_TYPE, C_TYPE)                                                                        \
   case DSPLIB_TYPE:                                                                                                   \
      adder_cn<C_TYPE>(pIn, pOut, numInputs, inChannels, inStrideElements, numSamples, outChannels, outStrideElements, \
                       oneChannelOutput, oneValueOutput, isInterleave);                                                \
      break;

   switch (dataType) {
      TISP_ADDER_CN_CASE(DSPLIB_INT8, int8_t)
      TISP_ADDER_CN_CASE(DSPLIB_UINT8, uint8_t)
      TISP_ADDER_CN_CASE(DSPLIB_INT16, int16_t)
      TISP_ADDER_CN_CASE(DSPLIB_UINT16, uint16_t)
      TISP_ADDER_CN_CASE(DSPLIB_INT32, int32_t)
      TISP_ADDER_CN_CASE(DSPLIB_UINT32, uint32_t)
      TISP_ADDER_CN_CASE(DSPLIB_INT64, int64_t)
      TISP_ADDER_CN_CASE(DSPLIB_UINT64, uint64_t)
      TISP_ADDER_CN_CASE(DSPLIB_FLOAT32, float)
      TISP_ADDER_CN_CASE(DSPLIB_FLOAT64, double)
   default:
      break;
   }
#undef TISP_ADDER_CN_CASE
}
