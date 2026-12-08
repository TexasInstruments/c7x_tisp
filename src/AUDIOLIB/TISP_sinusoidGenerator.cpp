// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_sinusoidGenerator.hpp>
#include <cstdio>

namespace TISP {
namespace AUDIOLIB {

//! [TISP::Sinusoidgenerator constructor]

template <typename T>
Sinusoidgenerator<T>::Sinusoidgenerator(const TISP_BufDescList        *pInputs,
                                        const TISP_BufDescList        *pOutputs,
                                        const SinusoidgeneratorConfig *pConfig,
                                        const char                    *nodeName,
                                        uint32_t                       nodeId,
                                        ErrorCtxt                     &errorCtx)
    : _out{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("Sinusoidgenerator constructor", "build params pointer pConfig is null");
   }
   else if (pConfig->smoothingTime < 0.0f) {
      errorCtx.setInvalidParameterError("Sinusoidgenerator constructor", "smoothingTime must not be negative");
   }
   else if (pConfig->samplingRate <= 0) {
      errorCtx.setInvalidParameterError("Sinusoidgenerator constructor", "samplingRate must be greater than zero");
   }
   else if (pConfig->executionMode > 1U) {
      errorCtx.setInvalidParameterError("Sinusoidgenerator constructor", "executionMode must be either zero or one");
   }
   else if (pConfig->startFrequency == 0.0f) {
      errorCtx.setInvalidParameterError("Sinusoidgenerator constructor", "startFrequency must not be zero");
   }
   else if (pConfig->targetFrequency == 0.0f) {
      errorCtx.setInvalidParameterError("Sinusoidgenerator constructor", "targetFrequency must not be zero");
   }
   else {
      /* Nothing to do here */
   }

   // Buffer checks (skipped once an error is set): no input, one output
   if (TISP_checkBufDescList<T>(pInputs, 0U, 0U, "Sinusoidgenerator constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "Sinusoidgenerator constructor (outputs)", errorCtx)) {
      _out = pOutputs->pDesc[0];

      if (((_out.isInterleave == 1U) ? _out.width : _out.height) != 1U) {
         errorCtx.setInvalidParameterError("Sinusoidgenerator constructor", "output 0 must have one channel");
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters (source node: no input buffer)
      const size_t numSamples = (_out.isInterleave == 1U) ? _out.height : _out.width;
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,startFreq=%.2f,targetFreq=%.2f,samplingRate=%d", numSamples,
                      static_cast<double>(pConfig->startFrequency), static_cast<double>(pConfig->targetFrequency),
                      pConfig->samplingRate);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, nullptr, pOutputs);

      /***********************************************************************/
      /* Initialize data structures required by AUDIOLIB_sinusoidGenerator from AUDIOLIB */
      /***********************************************************************/
      AUDIOLIB_sinusoidGenerator_InitArgs kerInitArgs;
      kerInitArgs.funcStyle     = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.executionMode = pConfig->executionMode;

      AUDIOLIB_sinusoidGenerator_SetArgs kerSetArgs;
      kerSetArgs.startFrequency  = pConfig->startFrequency;
      kerSetArgs.targetFrequency = pConfig->targetFrequency;
      kerSetArgs.startPhase      = pConfig->startPhase;
      kerSetArgs.smoothingTime   = pConfig->smoothingTime;
      kerSetArgs.samplingRate    = pConfig->samplingRate;
      kerSetArgs.data_type       = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);

      _handle = make_unique_handle<char>(AUDIOLIB_sinusoidGenerator_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("Sinusoidgenerator constructor", "failed to allocate sinusoidGenerator handle");
      }
      else {
         AUDIOLIB_bufParams1D_t bufParamsOut;
         bufParamsOut.data_type = AUDIOLIB_element_dType<T>::value;
         bufParamsOut.dim_x     = static_cast<uint32_t>(numSamples);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/
         AUDIOLIB_STATUS status =
             AUDIOLIB_sinusoidGenerator_init_checkParams(_handle.get(), &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init and set functions from AUDIOLIB for sinusoidGenerator to set SE/SA params */
         /******************************************************************************/
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_sinusoidGenerator_init_checkParams")) {
            status = AUDIOLIB_sinusoidGenerator_init(_handle.get(), &bufParamsOut, &kerInitArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_sinusoidGenerator_init")) {
               status = AUDIOLIB_sinusoidGenerator_set(_handle.get(), &kerSetArgs);
               errorCtx.remapXLIBError(status, "AUDIOLIB_sinusoidGenerator_set");
            }
         }
      }
   }
}

template <typename T> void *Sinusoidgenerator<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t Sinusoidgenerator<T>::getNumOutputs() const noexcept { return 1; }

//! [TISP::Sinusoidgenerator setAddr]
template <typename T> void Sinusoidgenerator<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeOut)) {
      _out.pBuf = addr.dst[0];
   }
}

template <typename T> void Sinusoidgenerator<T>::exec() noexcept
{
   AUDIOLIB_sinusoidGenerator_exec(_handle.get(), _out.pBuf);
}

template class Sinusoidgenerator<float>;

} // namespace AUDIOLIB
} // namespace TISP
