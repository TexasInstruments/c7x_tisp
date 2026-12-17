// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#ifndef TISP_ADDER_CN_H
#define TISP_ADDER_CN_H

#include <cstddef>
#include <cstdint>

/**
 * @brief Natural-C reference for the adder node.
 *
 * @param[in]  pIn               : numInputs input buffer pointers
 * @param[out] pOut              : output buffer
 * @param[in]  dataType          : DSPLIB data type of all buffers (integer or floating point)
 * @param[in]  numInputs         : number of input buffers
 * @param[in]  inChannels        : channel count of each input
 * @param[in]  inStrideElements  : row stride of each input, in elements
 * @param[in]  numSamples        : samples per channel
 * @param[in]  outChannels       : channel count of the output
 * @param[in]  outStrideElements : row stride of the output, in elements
 * @param[in]  oneChannelOutput  : 1 => sum all channels of all inputs into one output channel
 * @param[in]  oneValueOutput    : 1 => 1x1 output holding the sum of every element of every input
 * @param[in]  isInterleave      : 1 => interleaved layout (dim_x = channels), 0 => planar (dim_x = samples)
 */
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
                   uint8_t        isInterleave);

#endif /* TISP_ADDER_CN_H */
