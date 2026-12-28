// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_overwriteControl.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

template <typename T>
OverwriteControl<T>::OverwriteControl(const TISP_BufDescList                 *pInputs,
                                      const TISP_BufDescList                 *pOutputs,
                                      const OverwriteControlTunableParams<T> *pDefaultTunableParams,
                                      const char                             *nodeName,
                                      uint32_t                                nodeId,
                                      ErrorCtxt                              &errorCtx)
    : _in{}, _out{}, _tunableParams{}, _numChannels(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("OverwriteControl constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else {
      _tunableParams = *pDefaultTunableParams;
   }

   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "OverwriteControl constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "OverwriteControl constructor (outputs)", errorCtx)) {
      _in          = pInputs->pDesc[0];
      _out         = pOutputs->pDesc[0];
      _numChannels = (_in.isInterleave == 1U) ? _in.width : _in.height;

      if (_out.isInterleave != _in.isInterleave) {
         errorCtx.setInvalidParameterError("OverwriteControl constructor", "output 0 layout must match input 0");
      }
      else if ((_out.width != _in.width) || (_out.height != _in.height)) {
         errorCtx.setInvalidParameterError("OverwriteControl constructor", "output 0 size must match input 0");
      }
      else {
         (void) checkTunableParams(_tunableParams, "OverwriteControl constructor", errorCtx);
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "width=%zu,height=%zu,isInterleave=%u",
                      _in.width, _in.height, static_cast<uint32_t>(_in.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      AUDIOLIB_overwriteControl_InitArgs kerInitArgs;
      kerInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.isInterleave = _in.isInterleave;
      kerInitArgs.numChannels  = static_cast<uint32_t>(_numChannels);
      // The kernel reads its per-channel words with vector loads: the handle must be 64-byte aligned
      _handle = handleAllocator().allocate64ByteAligned<char>(AUDIOLIB_overwriteControl_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("OverwriteControl constructor", "failed to allocate overwriteControl handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn  = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsOut = TISP_toAudiolibBufParams2D<T>(_out);
         AUDIOLIB_STATUS        status =
             AUDIOLIB_overwriteControl_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_overwriteControl_init_checkParams")) {
            status = AUDIOLIB_overwriteControl_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         }
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_overwriteControl_init")) {
            AUDIOLIB_overwriteControl_SetArgs kerSetArgs;
            kerSetArgs.overwrite = _tunableParams.pOverwrite;
            kerSetArgs.value     = _tunableParams.pValue;
            status               = AUDIOLIB_overwriteControl_set(_handle.get(), &kerSetArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_overwriteControl_set");
         }
      }
   }
}

template <typename T>
bool OverwriteControl<T>::checkTunableParams(const OverwriteControlTunableParams<T> &params,
                                             const char                             *funcName,
                                             ErrorCtxt                              &errorCtx) noexcept
{
   if (params.pOverwrite == nullptr) {
      errorCtx.setNullPointerError(funcName, "pointer pOverwrite is null");
   }
   else if (params.pValue == nullptr) {
      errorCtx.setNullPointerError(funcName, "pointer pValue is null");
   }
   else {
      /* Nothing to do here */
   }

   return errorCtx.isSuccess();
}

template <typename T>
void OverwriteControl<T>::applyTunableParams(const OverwriteControlTunableParams<T> &params,
                                             ErrorCtxt                              &errorCtx) noexcept
{
   AUDIOLIB_overwriteControl_SetArgs kerSetArgs;
   kerSetArgs.overwrite   = params.pOverwrite;
   kerSetArgs.value       = params.pValue;
   AUDIOLIB_STATUS status = AUDIOLIB_overwriteControl_set(_handle.get(), &kerSetArgs);
   errorCtx.remapXLIBError(status, "AUDIOLIB_overwriteControl_set");

   // Only an accepted update reaches the node's arrays: a rejected one leaves them unchanged
   if (errorCtx.isSuccess()) {
      int32_t *pOverwrite = _tunableParams.pOverwrite;
      float   *pValue     = _tunableParams.pValue;
      if (params.pOverwrite != pOverwrite) {
         (void) memcpy(pOverwrite, params.pOverwrite, _numChannels * sizeof(int32_t));
      }
      if (params.pValue != pValue) {
         (void) memcpy(pValue, params.pValue, _numChannels * sizeof(float));
      }
   }
}

template <typename T> void *OverwriteControl<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t OverwriteControl<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *OverwriteControl<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t OverwriteControl<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void OverwriteControl<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void OverwriteControl<T>::exec() noexcept
{
   AUDIOLIB_overwriteControl_exec(_handle.get(), _in.pBuf, _out.pBuf);
}

template <typename T>
bool OverwriteControl<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   OverwriteControlTunableParams<T> params = _tunableParams;

   if (value == nullptr) {
      errorCtx.setNullPointerError("OverwriteControl::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<OverwriteControlParamId>(paramId)) {
      case OverwriteControlParamId::kOverwrite: {
         if (size < (_numChannels * sizeof(int32_t))) {
            errorCtx.setInvalidParameterError("OverwriteControl::setParams",
                                              "Value size smaller than expected for kOverwrite");
         }
         else {
            params.pOverwrite = static_cast<int32_t *>(value);
         }
         break;
      }
      case OverwriteControlParamId::kValue: {
         if (size < (_numChannels * sizeof(float))) {
            errorCtx.setInvalidParameterError("OverwriteControl::setParams",
                                              "Value size smaller than expected for kValue");
         }
         else {
            params.pValue = static_cast<float *>(value);
         }
         break;
      }
      case OverwriteControlParamId::kAll: {
         if (size < sizeof(OverwriteControlTunableParams<T>)) {
            errorCtx.setInvalidParameterError("OverwriteControl::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else {
            params = *static_cast<const OverwriteControlTunableParams<T> *>(value);
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("OverwriteControl::setParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess() && checkTunableParams(params, "OverwriteControl::setParams", errorCtx)) {
      applyTunableParams(params, errorCtx);
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool OverwriteControl<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = 0U;
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("OverwriteControl::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<OverwriteControlParamId>(paramId)) {
      case OverwriteControlParamId::kOverwrite:
         expectedSize = _numChannels * sizeof(int32_t);
         pSrc         = _tunableParams.pOverwrite;
         break;
      case OverwriteControlParamId::kValue:
         expectedSize = _numChannels * sizeof(float);
         pSrc         = _tunableParams.pValue;
         break;
      case OverwriteControlParamId::kAll:
         expectedSize = sizeof(OverwriteControlTunableParams<T>);
         break;
      default:
         errorCtx.setInvalidParameterError("OverwriteControl::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("OverwriteControl::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("OverwriteControl::getParams", "Value size smaller than expected");
      }
      else if (static_cast<OverwriteControlParamId>(paramId) == OverwriteControlParamId::kAll) {
         OverwriteControlTunableParams<T> *pParams = static_cast<OverwriteControlTunableParams<T> *>(value);
         if ((pParams->pOverwrite == nullptr) || (pParams->pValue == nullptr)) {
            errorCtx.setNullPointerError("OverwriteControl::getParams", "pointer pOverwrite or pValue is null");
         }
         else {
            int32_t *pOverwrite = pParams->pOverwrite;
            float   *pValue     = pParams->pValue;
            if (pOverwrite != _tunableParams.pOverwrite) {
               (void) memcpy(pOverwrite, _tunableParams.pOverwrite, _numChannels * sizeof(int32_t));
            }
            if (pValue != _tunableParams.pValue) {
               (void) memcpy(pValue, _tunableParams.pValue, _numChannels * sizeof(float));
            }
            pParams->pOverwrite = pOverwrite;
            pParams->pValue     = pValue;
         }
      }
      else if (value != pSrc) {
         (void) memcpy(value, pSrc, expectedSize);
      }
      else {
         /* Nothing to do here */
      }
      *size = expectedSize;
   }

   return errorCtx.isSuccess();
}

template class OverwriteControl<float>;
template class OverwriteControl<int32_t>;

} // namespace AUDIOLIB
} // namespace TISP
