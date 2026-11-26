// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_integerToBitField_cn.h"
#include <dsplib.h>

template <typename dataTypeIn, typename dataTypeOut>
void DSPLIB_integerToBitField_exec_cn(void    *pIn,
                                      void    *pOut,
                                      uint32_t numBits,
                                      uint32_t bitOrder,
                                      size_t   widthIn,
                                      size_t   heightIn,
                                      size_t   strideIn,
                                      size_t   strideOut)
{
   /* Typecast void pointers to respective data type */
   dataTypeIn  *pInLocal  = (dataTypeIn *) pIn;
   dataTypeOut *pOutLocal = (dataTypeOut *) pOut;

   for (size_t i = 0; i < heightIn; i++) {
      for (size_t j = 0; j < widthIn; j++) {
         /* Casting to uint64_t gives the two's complement bit pattern also for negative values */
         uint64_t value = (uint64_t) pInLocal[i * strideIn + j];
         for (uint32_t k = 0; k < numBits; k++) {
            uint32_t bitPos                            = (bitOrder == 0U) ? (numBits - 1U - k) : k;
            pOutLocal[i * strideOut + j * numBits + k] = (dataTypeOut) ((value >> bitPos) & 1U);
         }
      }
   }
   return;
}

void DSPLIB_integerToBitField_cn(void    *pIn,
                                 void    *pOut,
                                 uint32_t data_type,
                                 uint32_t numBits,
                                 uint32_t bitOrder,
                                 size_t   widthIn,
                                 size_t   heightIn,
                                 size_t   strideIn,
                                 size_t   strideOut)
{
   if (data_type == DSPLIB_INT8) {
      DSPLIB_integerToBitField_exec_cn<int8_t, int8_t>(pIn, pOut, numBits, bitOrder, widthIn, heightIn, strideIn,
                                                       strideOut);
   }
   else if (data_type == DSPLIB_UINT8) {
      DSPLIB_integerToBitField_exec_cn<uint8_t, uint8_t>(pIn, pOut, numBits, bitOrder, widthIn, heightIn, strideIn,
                                                         strideOut);
   }
   else if (data_type == DSPLIB_INT16) {
      DSPLIB_integerToBitField_exec_cn<int16_t, int8_t>(pIn, pOut, numBits, bitOrder, widthIn, heightIn, strideIn,
                                                        strideOut);
   }
   else if (data_type == DSPLIB_UINT16) {
      DSPLIB_integerToBitField_exec_cn<uint16_t, uint8_t>(pIn, pOut, numBits, bitOrder, widthIn, heightIn, strideIn,
                                                          strideOut);
   }
   else if (data_type == DSPLIB_INT32) {
      DSPLIB_integerToBitField_exec_cn<int32_t, int8_t>(pIn, pOut, numBits, bitOrder, widthIn, heightIn, strideIn,
                                                        strideOut);
   }
   else if (data_type == DSPLIB_UINT32) {
      DSPLIB_integerToBitField_exec_cn<uint32_t, uint8_t>(pIn, pOut, numBits, bitOrder, widthIn, heightIn, strideIn,
                                                          strideOut);
   }
   else if (data_type == DSPLIB_INT64) {
      DSPLIB_integerToBitField_exec_cn<int64_t, int8_t>(pIn, pOut, numBits, bitOrder, widthIn, heightIn, strideIn,
                                                        strideOut);
   }
   else if (data_type == DSPLIB_UINT64) {
      DSPLIB_integerToBitField_exec_cn<uint64_t, uint8_t>(pIn, pOut, numBits, bitOrder, widthIn, heightIn, strideIn,
                                                          strideOut);
   }
}
