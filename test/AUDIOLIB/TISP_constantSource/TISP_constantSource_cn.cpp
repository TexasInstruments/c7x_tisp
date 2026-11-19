// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_constantSource_cn.h"
#include <audiolib.h>

void TISP_constantSource_cn(void *pOut, size_t numElements, float value, uint8_t hasControl, float controlValue)
{
   float *pOutLocal = static_cast<float *>(pOut);

   // One float32 multiply when the control pin is used, as the kernel does
   float x = value;
   if (hasControl != 0U) {
      x = x * controlValue;
   }

   for (size_t i = 0; i < numElements; i++) {
      pOutLocal[i] = x;
   }
}
