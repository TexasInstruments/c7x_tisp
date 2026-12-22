// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include "common/AUDIOLIB_types.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_multiplexer.hpp>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>

namespace TISP {
namespace AUDIOLIB {

//! [TISP::Multiplexer constructor]

template <typename T>
Multiplexer<T>::Multiplexer(const TISP_BufDescList *pInputs,
                            const TISP_BufDescList *pOutputs,
                            const MultiplexerTunableParams<T> *pDefaultTunableParams,
                            const char             *nodeName,
                            uint32_t                nodeId,
                            ErrorCtxt              &errorCtx)
    : _numInputs(0U), _in{}, _out{}, _pY(nullptr), _inputIdx(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   size_t width        = 0U;
   size_t height       = 0U;
   bool   isInterleave = false;

   if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("Multiplexer constructor", "default params pointer pDefaultTunableParams is null");
   }

   // Buffer checks (skipped once an error is set): 1..kMaxSrcAddr inputs and one output
   if (errorCtx.isSuccess() && TISP_checkBufDescList<T>(pInputs, 1U, static_cast<size_t>(kMaxSrcAddr), "Multiplexer constructor (inputs)",
                                errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "Multiplexer constructor (outputs)", errorCtx)) {
      _numInputs   = pInputs->numBufs;
      _out         = pOutputs->pDesc[0];
      _pY          = static_cast<T *>(_out.pBuf);
      width        = _out.width;
      height       = _out.height;
      isInterleave = (_out.isInterleave == 1U);

      for (size_t i = 0U; (i < _numInputs) && errorCtx.isSuccess(); i++) {
         const TISP_BufDesc2D &in = pInputs->pDesc[i]; // NOLINT(MISRA.PTR.ARITH)
         if (in.isInterleave != _out.isInterleave) {
            errorCtx.setInvalidParameterError("Multiplexer constructor", "input and output interleave must match");
         }
         else if ((in.width != width) || (in.height != height)) {
            errorCtx.setInvalidParameterError("Multiplexer constructor",
                                              "every input must have the output width and height");
         }
         else if (in.pitchBytes != pInputs->pDesc[0].pitchBytes) { // NOLINT(MISRA.PTR.ARITH)
            errorCtx.setInvalidParameterError("Multiplexer constructor", "every input must have the same pitch");
         }
         else {
            _in[i] = in;
         }
      }

      if (errorCtx.isSuccess()) {
         _inputIdx = (pDefaultTunableParams->srcIndex >= _numInputs) ? 0U : pDefaultTunableParams->srcIndex;
      }
   }

   (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                   "numInputs=%zu,widthIn=%zu,heightIn=%zu,isInterleave=%u", _numInputs, width, height,
                   static_cast<uint32_t>(isInterleave));

   if (errorCtx.isSuccess()) {
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /***********************************************************************/
      /* Initialize data structures required by DSPLIB_blkCopy2D             */
      /***********************************************************************/
      DSPLIB_blkCopy2DInitArgs kerInitArgs;
      kerInitArgs.funcStyle = DSPLIB_FUNCTION_OPTIMIZED;

      _handle = make_unique_handle<char>(DSPLIB_blkCopy2D_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("Multiplexer constructor", "failed to allocate blkCopy2D handle");
      }

      if (errorCtx.isSuccess()) {
         // All inputs share one pitch, so a single copy handle serves whichever input is selected
         DSPLIB_bufParams2D_t bufParamsIn;
         DSPLIB_bufParams2D_t bufParamsOut;

         bufParamsIn.data_type = AUDIOLIB_element_dType<T>::value;
         bufParamsIn.dim_x     = static_cast<uint32_t>(width);
         bufParamsIn.dim_y     = static_cast<uint32_t>(height);
         bufParamsIn.stride_y  = static_cast<int32_t>(_in[0].pitchBytes);

         bufParamsOut.data_type = AUDIOLIB_element_dType<T>::value;
         bufParamsOut.dim_x     = static_cast<uint32_t>(width);
         bufParamsOut.dim_y     = static_cast<uint32_t>(height);
         bufParamsOut.stride_y  = static_cast<int32_t>(_out.pitchBytes);

         DSPLIB_STATUS status =
             DSPLIB_blkCopy2D_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "DSPLIB_blkCopy2D_init_checkParams")) {
            status = DSPLIB_blkCopy2D_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
            (void) errorCtx.remapXLIBError(status, "DSPLIB_blkCopy2D_init");
         }
      }
   }
}

template <typename T>
bool Multiplexer<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("Multiplexer::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<MultiplexerParamId>(paramId)) {
      case MultiplexerParamId::kSrcIndex: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("Multiplexer::setParams",
                                              "Value size smaller than expected for kSrcIndex");
         }
         else {
            uint32_t srcIndex = 0;
            memcpy(&srcIndex, value, sizeof(uint32_t));
            if (srcIndex < _numInputs) {
               _inputIdx = srcIndex;
            }
            else {
               errorCtx.setInvalidParameterError("Multiplexer::setParams", "srcIndex out of bounds");
            }
         }
         break;
      }
      case MultiplexerParamId::kAll: {
         const MultiplexerTunableParams<T> *pParams = static_cast<const MultiplexerTunableParams<T> *>(value);
         if (size < sizeof(MultiplexerTunableParams<T>)) {
            errorCtx.setInvalidParameterError("Multiplexer::setParams", "Value size smaller than expected for kAll");
         }
         else if (pParams->srcIndex >= _numInputs) {
            errorCtx.setInvalidParameterError("Multiplexer::setParams", "srcIndex out of bounds");
         }
         else {
            _inputIdx = pParams->srcIndex;
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("Multiplexer::setParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool Multiplexer<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("Multiplexer::getParams", "value pointer is null");
   }
   else if (size == nullptr) {
      errorCtx.setNullPointerError("Multiplexer::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<MultiplexerParamId>(paramId)) {
      case MultiplexerParamId::kSrcIndex: {
         if (*size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("Multiplexer::getParams", "Provided buffer size is too small");
         }
         else {
            uint32_t srcIndex = static_cast<uint32_t>(_inputIdx);
            memcpy(value, &srcIndex, sizeof(uint32_t));
         }
         *size = sizeof(uint32_t);
         break;
      }
      case MultiplexerParamId::kAll: {
         if (*size < sizeof(MultiplexerTunableParams<T>)) {
            errorCtx.setInvalidParameterError("Multiplexer::getParams", "Provided buffer size is too small");
         }
         else {
            MultiplexerTunableParams<T> *pParams = static_cast<MultiplexerTunableParams<T> *>(value);
            pParams->srcIndex = static_cast<uint32_t>(_inputIdx);
         }
         *size = sizeof(MultiplexerTunableParams<T>);
         break;
      }
      default:
         errorCtx.setInvalidParameterError("Multiplexer::getParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T> void *Multiplexer<T>::getInputAddr(size_t index) const noexcept
{
   void *result = nullptr;
   if (index < _numInputs) {
      result = _in[index].pBuf;
   }
   return result;
}

template <typename T> void *Multiplexer<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? static_cast<void *>(_pY) : nullptr;
}

template <typename T> size_t Multiplexer<T>::getNumInputs() const noexcept { return _numInputs; }

template <typename T> size_t Multiplexer<T>::getNumOutputs() const noexcept { return 1; }

//! [TISP::Multiplexer setAddr]
template <typename T> void Multiplexer<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      for (size_t i = 0U; i < _numInputs; i++) {
         _in[i].pBuf = addr.src[i];
      }
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addr.dst[0];
      _pY       = static_cast<T *>(addr.dst[0]);
   }
}

template <typename T> void Multiplexer<T>::exec() noexcept
{
   DSPLIB_blkCopy2D_exec(_handle.get(), _in[_inputIdx].pBuf, _pY);
}

//! [TISP::Multiplexer getNodeName]

//! [TISP::Multiplexer getNodeId]

//! [TISP::Multiplexer getParams]

template class Multiplexer<float>;
template class Multiplexer<double>;

} // namespace AUDIOLIB
} // namespace TISP
