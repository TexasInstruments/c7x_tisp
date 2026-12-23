// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_multiplexer_cn.h"
#include <audiolib.h>

#if defined(HOST_EMULATION)
#define RESTRICT
#else
#define RESTRICT restrict
#endif

template <typename dataType>
void AUDIOLIB_multiplexer_exec_cn(void   **pIn,
                                  void    *pOut,
                                  size_t   widthIn,
                                  size_t   heightIn,
                                  size_t   inputs,
                                  size_t  *pPrevIdx,
                                  size_t  *pCurrentIdx,
                                  size_t   strideInElementsY,
                                  size_t   strideOutElements)
{
   if (*pCurrentIdx >= inputs) {
      *pCurrentIdx = *pPrevIdx;
   }

   /* Typecast void pointers to respective data type */
   const dataType *pInLocal  = (const dataType *) pIn[*pCurrentIdx];
   dataType       *pOutLocal = (dataType *) pOut;

   for (size_t row = 0; row < heightIn; row++) {
      for (size_t col = 0; col < widthIn; col++) {
         pOutLocal[(row * strideOutElements) + col] = pInLocal[(row * strideInElementsY) + col];
      }
   }
}

void AUDIOLIB_multiplexer_cn(void   **pIn,
                             void    *pOut,
                             size_t   widthIn,
                             size_t   heightIn,
                             size_t   inputs,
                             size_t  *pPrevIdx,
                             size_t  *pCurrentIdx,
                             size_t   strideInElementsY,
                             size_t   strideOutElements,
                             uint32_t data_type)
{
   if (data_type == AUDIOLIB_FLOAT32) {
      AUDIOLIB_multiplexer_exec_cn<float>(pIn, pOut, widthIn, heightIn, inputs, pPrevIdx, pCurrentIdx,
                                          strideInElementsY, strideOutElements);
   }
   else if (data_type == AUDIOLIB_FLOAT64) {
      AUDIOLIB_multiplexer_exec_cn<double>(pIn, pOut, widthIn, heightIn, inputs, pPrevIdx, pCurrentIdx,
                                           strideInElementsY, strideOutElements);
   }
}
