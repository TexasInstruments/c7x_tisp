// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_polarityInverterN.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

template <typename T>
PolarityInverterN<T>::PolarityInverterN(const TISP_BufDescList                  *pInputs,
                                        const TISP_BufDescList                  *pOutputs,
                                        const PolarityInverterNConfig           *pConfig,
                                        const PolarityInverterNTunableParams<T> *pDefaultTunableParams,
                                        const char                              *nodeName,
                                        uint32_t                                 nodeId,
                                        ErrorCtxt                               &errorCtx)
    : _in{}, _out{}, _config{}, _tunableParams{}, _numChannels(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("PolarityInverterN constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("PolarityInverterN constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else if (pDefaultTunableParams->pIsInverted == nullptr) {
      errorCtx.setNullPointerError("PolarityInverterN constructor",
                                   "pointer pDefaultTunableParams->pIsInverted is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "PolarityInverterN constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "PolarityInverterN constructor (outputs)", errorCtx)) {
      _in          = pInputs->pDesc[0];
      _out         = pOutputs->pDesc[0];
      _numChannels = (_in.isInterleave == 1U) ? _in.width : _in.height;

      if (_out.isInterleave != _in.isInterleave) {
         errorCtx.setInvalidParameterError("PolarityInverterN constructor", "output 0 layout must match input 0");
      }
      else if ((_config.samplingRate < 1.0f) || (_config.samplingRate > 192000.0f)) {
         errorCtx.setInvalidParameterError("PolarityInverterN constructor", "samplingRate is out of range");
      }
      else {
         (void) checkTunableParams(_tunableParams, "PolarityInverterN constructor", errorCtx);
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "width=%zu,height=%zu,isInterleave=%u",
                      _in.width, _in.height, static_cast<uint32_t>(_in.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      AUDIOLIB_gainNChSmoothing_InitArgs kerInitArgs;
      kerInitArgs.funcStyle     = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.samplingRate  = _config.samplingRate;
      kerInitArgs.isInterleaved = _in.isInterleave;
      // The kernel reads its per-channel state with vector loads: the handle must be 64-byte aligned
      _handle = handleAllocator().allocate64ByteAligned<char>(AUDIOLIB_gainNChSmoothing_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("PolarityInverterN constructor", "failed to allocate polarityInverterN handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn  = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsOut = TISP_toAudiolibBufParams2D<T>(_out);
         AUDIOLIB_STATUS        status =
             AUDIOLIB_gainNChSmoothing_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_gainNChSmoothing_init_checkParams")) {
            status = AUDIOLIB_gainNChSmoothing_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         }
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_gainNChSmoothing_init")) {
            // Every channel fades to its polarity, +1 or -1 when inverted, over the configured smoothingTime
            float polarity[AUDIOLIB_GAINNCHSMOOTHING_MAX_NUM_CHANNELS];
            for (size_t ch = 0U; ch < _numChannels; ch++) {
               polarity[ch] = (_tunableParams.pIsInverted[ch] == 1U) ? -1.0f : 1.0f; // NOLINT(MISRA.PTR.ARITH)
            }
            AUDIOLIB_gainNChSmoothing_SetArgs kerSetArgs;
            kerSetArgs.gain     = polarity;
            kerSetArgs.fadeTime = _tunableParams.smoothingTime;
            kerSetArgs.fadeType = AUDIOLIB_GAINNCHSMOOTHING_FADE_TYPE_SMOOTH;
            status              = AUDIOLIB_gainNChSmoothing_set(_handle.get(), &kerSetArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_gainNChSmoothing_set");
         }
      }
   }
}

template <typename T>
bool PolarityInverterN<T>::checkTunableParams(const PolarityInverterNTunableParams<T> &params,
                                              const char                              *funcName,
                                              ErrorCtxt                               &errorCtx) noexcept
{
   if (params.bypassMode > 1U) {
      errorCtx.setInvalidParameterError(funcName, "bypassMode is out of range");
   }
   else if (params.pIsInverted == nullptr) {
      errorCtx.setNullPointerError(funcName, "pointer pIsInverted is null");
   }
   else if ((params.smoothingTime < 0.0f) || (params.smoothingTime > 10000.0f)) {
      errorCtx.setInvalidParameterError(funcName, "smoothingTime is out of range");
   }
   else {
      for (size_t ch = 0U; ch < _numChannels; ch++) {
         if (params.pIsInverted[ch] > 1U) { // NOLINT(MISRA.PTR.ARITH)
            errorCtx.setInvalidParameterError(funcName, "isInverted is out of range");
            break;
         }
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
void PolarityInverterN<T>::applyTunableParams(const PolarityInverterNTunableParams<T> &params,
                                              ErrorCtxt                               &errorCtx) noexcept
{
   float polarity[AUDIOLIB_GAINNCHSMOOTHING_MAX_NUM_CHANNELS];
   for (size_t ch = 0U; ch < _numChannels; ch++) {
      polarity[ch] = (params.pIsInverted[ch] == 1U) ? -1.0f : 1.0f; // NOLINT(MISRA.PTR.ARITH)
   }
   AUDIOLIB_gainNChSmoothing_SetArgs kerSetArgs;
   kerSetArgs.gain        = polarity;
   kerSetArgs.fadeTime    = params.smoothingTime;
   kerSetArgs.fadeType    = AUDIOLIB_GAINNCHSMOOTHING_FADE_TYPE_SMOOTH;
   AUDIOLIB_STATUS status = AUDIOLIB_gainNChSmoothing_set(_handle.get(), &kerSetArgs);
   errorCtx.remapXLIBError(status, "AUDIOLIB_gainNChSmoothing_set");

   // Only an accepted update reaches the node's flag array: a rejected one leaves it unchanged
   if (errorCtx.isSuccess()) {
      uint32_t *pIsInverted = _tunableParams.pIsInverted;
      if (params.pIsInverted != pIsInverted) {
         (void) memcpy(pIsInverted, params.pIsInverted, _numChannels * sizeof(uint32_t));
      }
      _tunableParams             = params;
      _tunableParams.pIsInverted = pIsInverted;
   }
}

template <typename T> void *PolarityInverterN<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t PolarityInverterN<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *PolarityInverterN<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t PolarityInverterN<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void PolarityInverterN<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void PolarityInverterN<T>::bypassCopy() noexcept
{
   const size_t rowBytes = _in.width * sizeof(T);

   if (_in.pBuf != _out.pBuf) {
      if ((_in.pitchBytes == rowBytes) && (_out.pitchBytes == rowBytes)) {
         (void) memcpy(_out.pBuf, _in.pBuf, rowBytes * _in.height);
      }
      else {
         uint8_t       *pDst = static_cast<uint8_t *>(_out.pBuf);
         const uint8_t *pSrc = static_cast<const uint8_t *>(_in.pBuf);

         for (size_t i = 0; i < _in.height; i++) {
            (void) memcpy(&pDst[i * _out.pitchBytes], &pSrc[i * _in.pitchBytes], rowBytes); // NOLINT(MISRA.PTR.ARITH)
         }
      }
   }
}

template <typename T> void PolarityInverterN<T>::exec() noexcept
{
   if (_tunableParams.bypassMode != 0U) {
      bypassCopy();
   }
   else {
      AUDIOLIB_gainNChSmoothing_exec(_handle.get(), _in.pBuf, _out.pBuf);
   }
}

template <typename T>
bool PolarityInverterN<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   PolarityInverterNTunableParams<T> params = _tunableParams;

   if (value == nullptr) {
      errorCtx.setNullPointerError("PolarityInverterN::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<PolarityInverterNParamId>(paramId)) {
      case PolarityInverterNParamId::kBypass: {
         if (size < sizeof(params.bypassMode)) {
            errorCtx.setInvalidParameterError("PolarityInverterN::setParams",
                                              "Value size smaller than expected for kBypass");
         }
         else {
            (void) memcpy(&params.bypassMode, value, sizeof(params.bypassMode));
         }
         break;
      }
      case PolarityInverterNParamId::kIsInverted: {
         if (size < (_numChannels * sizeof(uint32_t))) {
            errorCtx.setInvalidParameterError("PolarityInverterN::setParams",
                                              "Value size smaller than expected for kIsInverted");
         }
         else {
            params.pIsInverted = static_cast<uint32_t *>(value);
         }
         break;
      }
      case PolarityInverterNParamId::kSmoothingTime: {
         if (size < sizeof(params.smoothingTime)) {
            errorCtx.setInvalidParameterError("PolarityInverterN::setParams",
                                              "Value size smaller than expected for kSmoothingTime");
         }
         else {
            (void) memcpy(&params.smoothingTime, value, sizeof(params.smoothingTime));
         }
         break;
      }
      case PolarityInverterNParamId::kAll: {
         if (size < sizeof(PolarityInverterNTunableParams<T>)) {
            errorCtx.setInvalidParameterError("PolarityInverterN::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else {
            params = *static_cast<const PolarityInverterNTunableParams<T> *>(value);
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("PolarityInverterN::setParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess() && checkTunableParams(params, "PolarityInverterN::setParams", errorCtx)) {
      if (static_cast<PolarityInverterNParamId>(paramId) == PolarityInverterNParamId::kBypass) {
         // Bypass is node local state: the kernel never sees it
         _tunableParams.bypassMode = params.bypassMode;
      }
      else {
         applyTunableParams(params, errorCtx);
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool PolarityInverterN<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = 0U;
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("PolarityInverterN::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<PolarityInverterNParamId>(paramId)) {
      case PolarityInverterNParamId::kBypass:
         expectedSize = sizeof(_tunableParams.bypassMode);
         pSrc         = &_tunableParams.bypassMode;
         break;
      case PolarityInverterNParamId::kIsInverted:
         expectedSize = _numChannels * sizeof(uint32_t);
         pSrc         = _tunableParams.pIsInverted;
         break;
      case PolarityInverterNParamId::kSmoothingTime:
         expectedSize = sizeof(_tunableParams.smoothingTime);
         pSrc         = &_tunableParams.smoothingTime;
         break;
      case PolarityInverterNParamId::kAll:
         expectedSize = sizeof(PolarityInverterNTunableParams<T>);
         break;
      default:
         errorCtx.setInvalidParameterError("PolarityInverterN::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("PolarityInverterN::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("PolarityInverterN::getParams", "Value size smaller than expected");
      }
      else if (static_cast<PolarityInverterNParamId>(paramId) == PolarityInverterNParamId::kAll) {
         PolarityInverterNTunableParams<T> *pParams = static_cast<PolarityInverterNTunableParams<T> *>(value);
         if (pParams->pIsInverted == nullptr) {
            errorCtx.setNullPointerError("PolarityInverterN::getParams", "pointer pIsInverted is null");
         }
         else {
            uint32_t *pIsInverted = pParams->pIsInverted;
            if (pIsInverted != _tunableParams.pIsInverted) {
               (void) memcpy(pIsInverted, _tunableParams.pIsInverted, _numChannels * sizeof(uint32_t));
            }
            *pParams             = _tunableParams;
            pParams->pIsInverted = pIsInverted;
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

template class PolarityInverterN<float>;

} // namespace AUDIOLIB
} // namespace TISP
