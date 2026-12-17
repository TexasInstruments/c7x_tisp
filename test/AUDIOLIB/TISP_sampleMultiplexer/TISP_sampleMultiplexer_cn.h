// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_sampleMultiplexer.hpp"

void AUDIOLIB_sampleMultiplexer_cn(void         **pIn,
                                   const int32_t *pCtrl,
                                   void          *pOut,
                                   uint32_t       dataType,
                                   uint32_t       numInputs,
                                   uint32_t       numChannels,
                                   uint32_t       numSamples,
                                   uint32_t       strideInElements,   // row pitch of every signal (elements)
                                   uint32_t       strideOutElements); // row pitch of the output (elements)

/* ======================================================================== */
/*  End of file:  TISP_sampleMultiplexer_cn.h                               */
/* ======================================================================== */
