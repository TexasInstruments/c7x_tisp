// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include <cstddef>
#include <cstdint>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "TISP_memoryBandwidthTest.hpp"

void TISP_memoryBandwidthTest_cn_set(size_t stateWidth, uint32_t fillPattern, uint32_t startCounter);

void TISP_memoryBandwidthTest_cn(size_t memSize, uint32_t blockWriteCount);
