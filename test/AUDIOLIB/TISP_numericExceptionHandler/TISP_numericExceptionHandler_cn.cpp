// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_numericExceptionHandler_cn.h"
#include <audiolib.h>
#include <cmath>

template <typename dataType>
static void AUDIOLIB_numericExceptionHandler_exec_cn(void    *pIn,
                                                     void    *pOut,
                                                     double   replaceValue,
                                                     size_t   widthIn,
                                                     size_t   heightIn,
                                                     size_t   strideIn,
                                                     size_t   strideOut,
                                                     uint32_t *replacedCount)
{
   const dataType *pInLocal  = (const dataType *) pIn;
   dataType       *pOutLocal = (dataType *) pOut;
   const dataType  replace   = (dataType) replaceValue;

   uint32_t reps = 0;

   for (size_t i = 0; i < heightIn; i++) {
      for (size_t j = 0; j < widthIn; j++) {
         dataType val = pInLocal[i * strideIn + j];

         const int cls = std::fpclassify(val);
         if ((cls != FP_ZERO) && (cls != FP_NORMAL)) { /* subnormal, Inf or NaN */
            reps++;
            val = replace;
         }

         pOutLocal[i * strideOut + j] = val;
      }
   }

   *replacedCount += reps;
}

void AUDIOLIB_numericExceptionHandler_cn(void    *pIn,
                                         void    *pOut,
                                         uint32_t data_type,
                                         double   replaceValue,
                                         size_t   widthIn,
                                         size_t   heightIn,
                                         size_t   strideIn,
                                         size_t   strideOut,
                                         uint32_t *replacedCount)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_numericExceptionHandler_exec_cn<float>(pIn, pOut, replaceValue, widthIn, heightIn, strideIn, strideOut,
                                                      replacedCount);
   }
   else if (data_type == AUDIOLIB_FLOAT64) {
      AUDIOLIB_numericExceptionHandler_exec_cn<double>(pIn, pOut, replaceValue, widthIn, heightIn, strideIn, strideOut,
                                                       replacedCount);
   }
}
