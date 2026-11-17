// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_asymmetricLimiter_cn.h"
#include <audiolib.h>

template <typename dataType>
void AUDIOLIB_asymmetricLimiter_exec_cn(void  *pIn,
                                        void  *pOut,
                                        float  lower,
                                        float  upper,
                                        size_t widthIn,
                                        size_t heightIn,
                                        size_t strideIn,
                                        size_t strideOut)
{
   /* Typecast void pointers to respective data type */
   const dataType *pInLocal  = (const dataType *) pIn;
   dataType       *pOutLocal = (dataType *) pOut;

   for (uint32_t i = 0; i < heightIn; i++) {
      for (uint32_t j = 0; j < widthIn; j++) {
         /* The lower bound is applied first, then the upper one, so upper wins when lower > upper */
         dataType val = pInLocal[i * strideIn + j];
         val          = (val < lower) ? (dataType) lower : val;
         val          = (val > upper) ? (dataType) upper : val;

         pOutLocal[i * strideOut + j] = val;
      }
   }
}

void AUDIOLIB_asymmetricLimiter_cn(void    *pIn,
                                   void    *pOut,
                                   uint32_t data_type,
                                   float    lower,
                                   float    upper,
                                   size_t   widthIn,
                                   size_t   heightIn,
                                   size_t   strideIn,
                                   size_t   strideOut)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_asymmetricLimiter_exec_cn<float>(pIn, pOut, lower, upper, widthIn, heightIn, strideIn, strideOut);
   }
   else if (data_type == AUDIOLIB_FLOAT64) {
      AUDIOLIB_asymmetricLimiter_exec_cn<double>(pIn, pOut, lower, upper, widthIn, heightIn, strideIn, strideOut);
   }
}
