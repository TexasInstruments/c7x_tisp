// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_upSample.hpp>

namespace TISP {
namespace AUDIOLIB {
//! [TISP::UpSample constructor]

template <typename T>
UpSample<T>::UpSample(const TISP_BufDescList *pInputs,
                      const TISP_BufDescList *pOutputs,
                      const UpSampleConfig   *pConfig,
                      const char             *nodeName,
                      uint32_t                nodeId,
                      ErrorCtxt              &errorCtx)
    : _in{}, _out{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("UpSample constructor", "build params pointer pConfig is null");
   }
   else if (pConfig->upSampleRatio < 1U) {
      errorCtx.setInvalidParameterError("UpSample constructor", "upSampleRatio must be at least 1");
   }
   else if (pConfig->phase >= pConfig->upSampleRatio) {
      errorCtx.setInvalidParameterError("UpSample constructor", "phase must be less than upSampleRatio");
   }
   else {
      /* Nothing to do here */
   }

   // Buffer checks (skipped once an error is set): one input, one output
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "UpSample constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "UpSample constructor (outputs)", errorCtx)) {
      _in  = pInputs->pDesc[0];
      _out = pOutputs->pDesc[0];

      /* Sample axis is the width for non-interleaved data and the height for interleaved data; the
       * product is formed in 64 bits so a wrapped result cannot pass the check. */
      const bool     isInterleave = (_in.isInterleave == 1U);
      const uint64_t inSamples    = isInterleave ? _in.height : _in.width;
      const uint64_t outSamples   = isInterleave ? _out.height : _out.width;
      const size_t   inChannels   = isInterleave ? _in.width : _in.height;
      const size_t   outChannels  = isInterleave ? _out.width : _out.height;

      if (_in.isInterleave != _out.isInterleave) {
         errorCtx.setInvalidParameterError("UpSample constructor", "input and output interleave must match");
      }
      else if (inChannels != outChannels) {
         errorCtx.setInvalidParameterError("UpSample constructor",
                                           "input and output must have the same number of channels");
      }
      else if (outSamples != (static_cast<uint64_t>(pConfig->upSampleRatio) * inSamples)) {
         errorCtx.setInvalidParameterError("UpSample constructor",
                                           "output must have upSampleRatio times as many samples as the input");
      }
      else if (_in.pBuf == _out.pBuf) {
         errorCtx.setInvalidParameterError("UpSample constructor", "in-place operation is not supported");
      }
      else if ((reinterpret_cast<uintptr_t>(_in.pBuf) <
                reinterpret_cast<uintptr_t>(_out.pBuf) + _out.pitchBytes * _out.height) &&
               (reinterpret_cast<uintptr_t>(_out.pBuf) <
                reinterpret_cast<uintptr_t>(_in.pBuf) + _in.pitchBytes * _in.height)) {
         errorCtx.setInvalidParameterError("UpSample constructor", "input and output buffers must not overlap");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu, height=%zu, upSampleRatio=%u, phase=%u, isInterleave=%u", _in.width, _in.height,
                      pConfig->upSampleRatio, pConfig->phase, static_cast<uint32_t>(_in.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /***********************************************************************/
      /* Initialize data structures required by AUDIOLIB_upSample from AUDIOLIB */
      /***********************************************************************/
      AUDIOLIB_upSample_InitArgs kerInitArgs;
      kerInitArgs.funcStyle     = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.upSampleRatio = pConfig->upSampleRatio;
      kerInitArgs.phase         = pConfig->phase;
      kerInitArgs.isInterleave  = static_cast<uint32_t>(_in.isInterleave);

      _handle = make_unique_handle<char>(AUDIOLIB_upSample_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("UpSample constructor", "failed to allocate upSample handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn  = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsOut = TISP_toAudiolibBufParams2D<T>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/
         AUDIOLIB_STATUS status =
             AUDIOLIB_upSample_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from AUDIOLIB for upSample to set SE/SA params          */
         /******************************************************************************/
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_upSample_init_checkParams")) {
            status = AUDIOLIB_upSample_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_upSample_init");
         }
      }
   }
}

template <typename T> void *UpSample<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t UpSample<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *UpSample<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t UpSample<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void UpSample<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void UpSample<T>::exec() noexcept
{
   AUDIOLIB_upSample_exec(_handle.get(), _in.pBuf, _out.pBuf);
}

template class UpSample<float>;
template class UpSample<double>;

} // namespace AUDIOLIB
} // namespace TISP
