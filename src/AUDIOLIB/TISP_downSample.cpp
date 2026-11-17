// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_downSample.hpp>

namespace TISP {
namespace AUDIOLIB {
//! [TISP::DownSample constructor]

template <typename T>
DownSample<T>::DownSample(const TISP_BufDescList *pInputs,
                          const TISP_BufDescList *pOutputs,
                          const DownSampleConfig *pConfig,
                          const char             *nodeName,
                          uint32_t                nodeId,
                          ErrorCtxt              &errorCtx)
    : _in{}, _out{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("DownSample constructor", "build params pointer pConfig is null");
   }
   else if (pConfig->downSampleRatio < 1U) {
      errorCtx.setInvalidParameterError("DownSample constructor", "downSampleRatio must be at least 1");
   }
   else if (pConfig->phase >= pConfig->downSampleRatio) {
      errorCtx.setInvalidParameterError("DownSample constructor", "phase must be less than downSampleRatio");
   }
   else {
      /* Nothing to do here */
   }

   // Buffer checks (skipped once an error is set): one input, one output
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "DownSample constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "DownSample constructor (outputs)", errorCtx)) {
      _in  = pInputs->pDesc[0];
      _out = pOutputs->pDesc[0];

      /* Sample axis is the width for non-interleaved data and the height for interleaved data. */
      const bool   isInterleave = (_in.isInterleave == 1U);
      const size_t inSamples    = isInterleave ? _in.height : _in.width;
      const size_t outSamples   = isInterleave ? _out.height : _out.width;
      const size_t inChannels   = isInterleave ? _in.width : _in.height;
      const size_t outChannels  = isInterleave ? _out.width : _out.height;
      const size_t ratio        = static_cast<size_t>(pConfig->downSampleRatio);
      const size_t phase        = static_cast<size_t>(pConfig->phase);

      if (_in.isInterleave != _out.isInterleave) {
         errorCtx.setInvalidParameterError("DownSample constructor", "input and output interleave must match");
      }
      else if (inChannels != outChannels) {
         errorCtx.setInvalidParameterError("DownSample constructor",
                                           "input and output must have the same number of channels");
      }
      else if (inSamples <= phase) {
         errorCtx.setInvalidParameterError("DownSample constructor", "input must have more samples than phase");
      }
      else if (outSamples != (((inSamples - phase) + ratio - 1U) / ratio)) {
         errorCtx.setInvalidParameterError("DownSample constructor",
                                           "output must have ceil((input samples - phase) / downSampleRatio) samples");
      }
      else if (_in.pBuf == _out.pBuf) {
         errorCtx.setInvalidParameterError("DownSample constructor", "in-place operation is not supported");
      }
      else if ((reinterpret_cast<uintptr_t>(_in.pBuf) <
                reinterpret_cast<uintptr_t>(_out.pBuf) + _out.pitchBytes * _out.height) &&
               (reinterpret_cast<uintptr_t>(_out.pBuf) <
                reinterpret_cast<uintptr_t>(_in.pBuf) + _in.pitchBytes * _in.height)) {
         errorCtx.setInvalidParameterError("DownSample constructor", "input and output buffers must not overlap");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu, height=%zu, downSampleRatio=%u, phase=%u, isInterleave=%u", _in.width, _in.height,
                      pConfig->downSampleRatio, pConfig->phase, static_cast<uint32_t>(_in.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /*************************************************************************/
      /* Initialize data structures required by AUDIOLIB_downSample from AUDIOLIB */
      /*************************************************************************/
      AUDIOLIB_downSample_InitArgs kerInitArgs;
      kerInitArgs.funcStyle       = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.isInterleave    = static_cast<uint8_t>(_in.isInterleave);
      kerInitArgs.downSampleRatio = pConfig->downSampleRatio;
      kerInitArgs.phase           = pConfig->phase;

      _handle = make_unique_handle<char>(static_cast<size_t>(AUDIOLIB_downSample_getHandleSize(&kerInitArgs)));
      if (!_handle) {
         errorCtx.setMemoryError("DownSample constructor", "failed to allocate downSample handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn  = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsOut = TISP_toAudiolibBufParams2D<T>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/
         AUDIOLIB_STATUS status =
             AUDIOLIB_downSample_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from AUDIOLIB for downSample to set SE/SA params        */
         /******************************************************************************/
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_downSample_init_checkParams")) {
            status = AUDIOLIB_downSample_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
            (void) errorCtx.remapXLIBError(status, "AUDIOLIB_downSample_init");
         }
      }
   }
}

template <typename T> void *DownSample<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _in.pBuf : nullptr;
}

template <typename T> size_t DownSample<T>::getNumInputs() const noexcept { return 1U; }

template <typename T> void *DownSample<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _out.pBuf : nullptr;
}

template <typename T> size_t DownSample<T>::getNumOutputs() const noexcept { return 1U; }

template <typename T> void DownSample<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void DownSample<T>::exec() noexcept
{
   AUDIOLIB_downSample_exec(_handle.get(), _in.pBuf, _out.pBuf);
}

template class DownSample<float>;
template class DownSample<double>;

} // namespace AUDIOLIB
} // namespace TISP
