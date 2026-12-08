// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_EFFECTBLEND_SUPERNODE_I2D_I2D_O2D_IDAT_H

#define TISP_EFFECTBLEND_SUPERNODE_I2D_I2D_O2D_IDAT_H

#include <audiolib.h>

// include test infrastructure provided by TISP
#include "../common/TISP_test.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   uint8_t  testPattern;
   void    *staticIn0; /* dry, packed with pitch widthIn * sizeof(T) */
   void    *staticIn1; /* wet, packed with pitch widthIn * sizeof(T) */
   void    *staticOut; /* reference, packed with pitch widthIn * sizeof(T) */
   uint32_t dataType;
   uint32_t widthIn;
   uint32_t heightIn;
   uint32_t blockWidth;
   uint32_t blockHeight;
   uint32_t isInterleave;
   int32_t  samplingRate;
   float    startMix;
   float    mix;
   uint32_t mixType;
   float    smoothingTime;
   int32_t  outPitch; /* output row pitch in bytes */
   uint32_t testID;
} TISP_effectBlend_superNode_testParams_t;

void TISP_effectBlend_superNode_getTestParams(TISP_effectBlend_superNode_testParams_t **params, int32_t *numTests);

#ifdef __cplusplus
}
#endif

#endif /* define TISP_EFFECTBLEND_SUPERNODE_I2D_I2D_O2D_IDAT_H */
