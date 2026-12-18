// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once


// include test infrastructure
#include "../common/TISP_test.h"

typedef struct {
   uint32_t numCyclesPerBlock; /* ticks to consume per exec call */
   uint32_t retuneCycles;      /* ticks set with setParams before the second run, equal to numCyclesPerBlock => none */
   uint32_t numReps;
   uint32_t testID;
} TISP_CPULoader_testParams_t;

void TISP_CPULoader_getTestParams(TISP_CPULoader_testParams_t **params, int32_t *numTests);
