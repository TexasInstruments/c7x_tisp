// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <TISP_sampleMultiplexer.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

template <typename T>
SampleMultiplexer<T>::SampleMultiplexer(const TISP_BufDescList *pInputs,
                                        const TISP_BufDescList *pOutputs,
                                        const char             *nodeName,
                                        uint32_t                nodeId,
                                        ErrorCtxt              &errorCtx)
    : _inputs{}, _ctrl(nullptr), _out{}, _numInputs(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   // Buffer checks: inputs 0 to N - 1 are the signals (type T), input N the control (int32_t); one output
   if (pInputs == nullptr) {
      errorCtx.setNullPointerError("SampleMultiplexer constructor (inputs)", "buffer descriptor list is null");
   }
   else if ((pInputs->numBufs < 2U) || (pInputs->numBufs > static_cast<size_t>(kMaxSrcAddr))) {
      errorCtx.setInvalidParameterError("SampleMultiplexer constructor (inputs)", "unexpected number of buffers");
   }
   else {
      _numInputs                          = pInputs->numBufs - 1U;
      const TISP_BufDescList signalInputs = {pInputs->pDesc, _numInputs};
      if (TISP_checkBufDescList<T>(&signalInputs, 1U, _numInputs, "SampleMultiplexer constructor (inputs)", errorCtx)) {
         const TISP_BufDescList controlInputs = {&pInputs->pDesc[_numInputs], 1U}; // NOLINT(MISRA.PTR.ARITH)
         TISP_checkBufDescList<int32_t>(&controlInputs, 1U, 1U, "SampleMultiplexer constructor (control input)",
                                        errorCtx);
      }
   }

   if (errorCtx.isSuccess() &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "SampleMultiplexer constructor (outputs)", errorCtx)) {
      const TISP_BufDesc2D &in0     = pInputs->pDesc[0];
      const TISP_BufDesc2D &control = pInputs->pDesc[_numInputs]; // NOLINT(MISRA.PTR.ARITH)
      _out                          = pOutputs->pDesc[0];

      bool isPlanar        = (_out.isInterleave == 0U);
      bool isSameShape     = true;
      bool isOutputAnInput = (_out.pBuf == control.pBuf);
      for (size_t i = 0U; i < _numInputs; i++) {
         const TISP_BufDesc2D &in = pInputs->pDesc[i]; // NOLINT(MISRA.PTR.ARITH)
         _inputs[i]               = in.pBuf;
         isPlanar                 = isPlanar && (in.isInterleave == 0U);
         isSameShape =
             isSameShape && (in.width == in0.width) && (in.height == in0.height) && (in.pitchBytes == in0.pitchBytes);
         isOutputAnInput = isOutputAnInput || (_out.pBuf == in.pBuf);
      }
      _ctrl = control.pBuf;

      if (!isPlanar) {
         errorCtx.setInvalidParameterError("SampleMultiplexer constructor",
                                           "signals and output must be non-interleaved");
      }
      else if (!isSameShape) {
         errorCtx.setInvalidParameterError("SampleMultiplexer constructor",
                                           "every signal must have the same width, height and pitchBytes");
      }
      else if (control.height != 1U) {
         errorCtx.setInvalidParameterError("SampleMultiplexer constructor", "control must be a single row");
      }
      else if (isOutputAnInput) {
         errorCtx.setInvalidParameterError("SampleMultiplexer constructor",
                                           "output buffer must not be an input buffer");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      const TISP_BufDesc2D &in0     = pInputs->pDesc[0];
      const TISP_BufDesc2D &control = pInputs->pDesc[_numInputs]; // NOLINT(MISRA.PTR.ARITH)

      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "numInputs=%zu,numChannels=%zu,numSamples=%zu",
                      _numInputs, in0.height, in0.width);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /*********************************************************************************/
      /* Initialize data structures required by AUDIOLIB_sampleMultiplexer from AUDIOLIB */
      /*********************************************************************************/

      AUDIOLIB_sampleMultiplexer_InitArgs initArgs;
      initArgs.funcStyle = AUDIOLIB_FUNCTION_OPTIMIZED;
      initArgs.numInputs = static_cast<uint32_t>(_numInputs);

      _handle = make_unique_handle<char>(AUDIOLIB_sampleMultiplexer_getHandleSize(&initArgs));

      if (!_handle) {
         errorCtx.setMemoryError("SampleMultiplexer constructor", "failed to allocate sampleMultiplexer handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn  = TISP_toAudiolibBufParams2D<T>(in0);
         AUDIOLIB_bufParams2D_t bufParamsOut = TISP_toAudiolibBufParams2D<T>(_out);
         AUDIOLIB_bufParams1D_t bufParamsCtrl;
         bufParamsCtrl.data_type = static_cast<uint32_t>(AUDIOLIB_element_dType<int32_t>::value);
         bufParamsCtrl.dim_x     = static_cast<uint32_t>(control.width);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/

         AUDIOLIB_STATUS status = AUDIOLIB_sampleMultiplexer_init_checkParams(_handle.get(), &bufParamsIn,
                                                                              &bufParamsCtrl, &bufParamsOut, &initArgs);

         /******************************************************************************/
         /* Call init function from AUDIOLIB for sampleMultiplexer to set SE/SA params */
         /******************************************************************************/

         if (errorCtx.remapXLIBError(status, "AUDIOLIB_sampleMultiplexer_init_checkParams")) {
            status =
                AUDIOLIB_sampleMultiplexer_init(_handle.get(), &bufParamsIn, &bufParamsCtrl, &bufParamsOut, &initArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_sampleMultiplexer_init");
         }
      }
   }
}

template <typename T> void *SampleMultiplexer<T>::getInputAddr(size_t index) const noexcept
{
   void *pAddr = nullptr;

   if (index < _numInputs) {
      pAddr = _inputs[index];
   }
   else if (index == _numInputs) {
      pAddr = _ctrl;
   }
   else {
      /* Nothing to do here: invalid index */
   }

   return pAddr;
}

template <typename T> void *SampleMultiplexer<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t SampleMultiplexer<T>::getNumInputs() const noexcept { return _numInputs + 1U; }

template <typename T> size_t SampleMultiplexer<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void SampleMultiplexer<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      for (size_t i = 0U; i < _numInputs; i++) {
         _inputs[i] = addrs.src[i];
      }
      _ctrl = addrs.src[_numInputs];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void SampleMultiplexer<T>::exec() noexcept
{
   AUDIOLIB_sampleMultiplexer_exec(_handle.get(), _inputs.data(), _ctrl, _out.pBuf);
}

template class SampleMultiplexer<float>;
template class SampleMultiplexer<double>;

} // namespace AUDIOLIB
} // namespace TISP
