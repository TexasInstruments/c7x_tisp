// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_effectBlend.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

namespace {

constexpr float kMaxSmoothingTimeMs = 1000.0f;

bool isMixValid(float mix) noexcept { return (mix >= 0.0f) && (mix <= 1.0f); }

bool isSmoothingTimeValid(float smoothingTime) noexcept
{
   return (smoothingTime >= 0.0f) && (smoothingTime <= kMaxSmoothingTimeMs);
}

} // namespace

template <typename T>
EffectBlend<T>::EffectBlend(const TISP_BufDescList            *pInputs,
                            const TISP_BufDescList            *pOutputs,
                            const EffectBlendConfig           *pConfig,
                            const EffectBlendTunableParams<T> *pDefaultTunableParams,
                            const char                        *nodeName,
                            uint32_t                           nodeId,
                            ErrorCtxt                         &errorCtx)
    : _dry{}, _wet{}, _out{}, _config{}, _tunableParams{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("EffectBlend constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("EffectBlend constructor", "default params pointer pDefaultTunableParams is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   if (TISP_checkBufDescList<T>(pInputs, 2U, 2U, "EffectBlend constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "EffectBlend constructor (outputs)", errorCtx)) {
      _dry = pInputs->pDesc[0];
      _wet = pInputs->pDesc[1];
      _out = pOutputs->pDesc[0];

      if ((_wet.width != _dry.width) || (_wet.height != _dry.height) || (_wet.isInterleave != _dry.isInterleave)) {
         errorCtx.setInvalidParameterError("EffectBlend constructor", "wet input must match the dry input shape");
      }
      else if ((_out.width != _dry.width) || (_out.height != _dry.height) || (_out.isInterleave != _dry.isInterleave)) {
         errorCtx.setInvalidParameterError("EffectBlend constructor", "output must match the input shape");
      }
      else if ((_config.samplingRate < 1) || (_config.samplingRate > 192000)) {
         errorCtx.setInvalidParameterError("EffectBlend constructor", "samplingRate is out of range");
      }
      else if (!isMixValid(_tunableParams.mix)) {
         errorCtx.setInvalidParameterError("EffectBlend constructor", "mix is out of range");
      }
      else if (_tunableParams.mixType > static_cast<uint32_t>(AUDIOLIB_EFFECTBLEND_MIX_TYPE_MAX)) {
         errorCtx.setInvalidParameterError("EffectBlend constructor", "mixType is out of range");
      }
      else if (!isSmoothingTimeValid(_tunableParams.smoothingTime)) {
         errorCtx.setInvalidParameterError("EffectBlend constructor", "smoothingTime is out of range");
      }
      else if (_tunableParams.bypassMode > 1U) {
         errorCtx.setInvalidParameterError("EffectBlend constructor", "bypassMode is out of range");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "width=%zu,height=%zu,isInterleave=%u",
                      _dry.width, _dry.height, static_cast<uint32_t>(_dry.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      AUDIOLIB_effectBlend_InitArgs kerInitArgs;
      kerInitArgs.funcStyle     = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.samplingRate  = static_cast<float>(_config.samplingRate);
      kerInitArgs.isInterleaved = _dry.isInterleave;

      _handle = make_unique_handle<char>(AUDIOLIB_effectBlend_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("EffectBlend constructor", "failed to allocate effectBlend handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsDry = TISP_toAudiolibBufParams2D<T>(_dry);
         AUDIOLIB_bufParams2D_t bufParamsWet = TISP_toAudiolibBufParams2D<T>(_wet);
         AUDIOLIB_bufParams2D_t bufParamsOut = TISP_toAudiolibBufParams2D<T>(_out);

         AUDIOLIB_STATUS status = AUDIOLIB_effectBlend_init_checkParams(_handle.get(), &bufParamsDry, &bufParamsWet,
                                                                        &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_effectBlend_init_checkParams")) {
            status =
                AUDIOLIB_effectBlend_init(_handle.get(), &bufParamsDry, &bufParamsWet, &bufParamsOut, &kerInitArgs);
         }
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_effectBlend_init")) {
            AUDIOLIB_effectBlend_SetArgs kerSetArgs;
            kerSetArgs.mix           = _tunableParams.mix;
            kerSetArgs.mixType       = static_cast<uint8_t>(_tunableParams.mixType);
            kerSetArgs.smoothingTime = _tunableParams.smoothingTime;
            status                   = AUDIOLIB_effectBlend_set(_handle.get(), &kerSetArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_effectBlend_set");
         }
      }
   }
}

template <typename T> void *EffectBlend<T>::getInputAddr(size_t index) const noexcept
{
   void *pAddr = nullptr;

   if (index == 0U) {
      pAddr = _dry.pBuf;
   }
   else if (index == 1U) {
      pAddr = _wet.pBuf;
   }
   else {
      /* Nothing to do here */
   }

   return pAddr;
}

template <typename T> size_t EffectBlend<T>::getNumInputs() const noexcept { return 2; }

template <typename T> void *EffectBlend<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t EffectBlend<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void EffectBlend<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _dry.pBuf = addrs.src[0];
      _wet.pBuf = addrs.src[1];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void EffectBlend<T>::bypassCopy() noexcept
{
   const size_t rowBytes = _dry.width * sizeof(T);

   if (_dry.pBuf != _out.pBuf) {
      if ((_dry.pitchBytes == rowBytes) && (_out.pitchBytes == rowBytes)) {
         (void) memcpy(_out.pBuf, _dry.pBuf, rowBytes * _dry.height);
      }
      else {
         uint8_t       *pDst = static_cast<uint8_t *>(_out.pBuf);
         const uint8_t *pSrc = static_cast<const uint8_t *>(_dry.pBuf);

         for (size_t i = 0; i < _dry.height; i++) {
            (void) memcpy(&pDst[i * _out.pitchBytes], &pSrc[i * _dry.pitchBytes], rowBytes); // NOLINT(MISRA.PTR.ARITH)
         }
      }
   }
}

template <typename T> void EffectBlend<T>::exec() noexcept
{
   if (_tunableParams.bypassMode != 0U) {
      bypassCopy();
   }
   else {
      AUDIOLIB_effectBlend_exec(_handle.get(), _dry.pBuf, _wet.pBuf, _out.pBuf);
   }
}

template <typename T>
bool EffectBlend<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("EffectBlend::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<EffectBlendParamId>(paramId)) {
      case EffectBlendParamId::kMix: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("EffectBlend::setParams", "Value size smaller than expected for kMix");
         }
         else {
            float mix;
            memcpy(&mix, value, sizeof(float));
            if (!isMixValid(mix)) {
               errorCtx.setInvalidParameterError("EffectBlend::setParams", "mix is out of range");
            }
            else {
               _tunableParams.mix = mix;
            }
         }
         break;
      }
      case EffectBlendParamId::kMixType: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("EffectBlend::setParams",
                                              "Value size smaller than expected for kMixType");
         }
         else {
            uint32_t mixType;
            memcpy(&mixType, value, sizeof(uint32_t));
            if (mixType > static_cast<uint32_t>(AUDIOLIB_EFFECTBLEND_MIX_TYPE_MAX)) {
               errorCtx.setInvalidParameterError("EffectBlend::setParams", "mixType is out of range");
            }
            else {
               _tunableParams.mixType = mixType;
            }
         }
         break;
      }
      case EffectBlendParamId::kSmoothingTime: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("EffectBlend::setParams",
                                              "Value size smaller than expected for kSmoothingTime");
         }
         else {
            float smoothingTime;
            memcpy(&smoothingTime, value, sizeof(float));
            if (!isSmoothingTimeValid(smoothingTime)) {
               errorCtx.setInvalidParameterError("EffectBlend::setParams", "smoothingTime is out of range");
            }
            else {
               _tunableParams.smoothingTime = smoothingTime;
            }
         }
         break;
      }
      case EffectBlendParamId::kBypass: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("EffectBlend::setParams", "Value size smaller than expected for kBypass");
         }
         else {
            uint32_t bypassMode;
            memcpy(&bypassMode, value, sizeof(uint32_t));
            if (bypassMode > 1U) {
               errorCtx.setInvalidParameterError("EffectBlend::setParams", "bypassMode is out of range");
            }
            else {
               _tunableParams.bypassMode = bypassMode;
            }
         }
         break;
      }
      case EffectBlendParamId::kAll: {
         const EffectBlendTunableParams<T> *pParams = static_cast<const EffectBlendTunableParams<T> *>(value);
         if (size < sizeof(EffectBlendTunableParams<T>)) {
            errorCtx.setInvalidParameterError("EffectBlend::setParams", "Value size smaller than expected for kAll");
         }
         else if (!isMixValid(pParams->mix)) {
            errorCtx.setInvalidParameterError("EffectBlend::setParams", "mix is out of range");
         }
         else if (pParams->mixType > static_cast<uint32_t>(AUDIOLIB_EFFECTBLEND_MIX_TYPE_MAX)) {
            errorCtx.setInvalidParameterError("EffectBlend::setParams", "mixType is out of range");
         }
         else if (!isSmoothingTimeValid(pParams->smoothingTime)) {
            errorCtx.setInvalidParameterError("EffectBlend::setParams", "smoothingTime is out of range");
         }
         else if (pParams->bypassMode > 1U) {
            errorCtx.setInvalidParameterError("EffectBlend::setParams", "bypassMode is out of range");
         }
         else {
            _tunableParams.mix           = pParams->mix;
            _tunableParams.mixType       = pParams->mixType;
            _tunableParams.smoothingTime = pParams->smoothingTime;
            _tunableParams.bypassMode    = pParams->bypassMode;
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("EffectBlend::setParams", "Invalid paramId");
         break;
      }
   }

   // The kernel holds the parameters: hand it the new values; its running gains are kept
   if (errorCtx.isSuccess() && (paramId != static_cast<uint16_t>(EffectBlendParamId::kBypass))) {
      AUDIOLIB_effectBlend_SetArgs kerSetArgs;
      kerSetArgs.mix           = _tunableParams.mix;
      kerSetArgs.mixType       = static_cast<uint8_t>(_tunableParams.mixType);
      kerSetArgs.smoothingTime = _tunableParams.smoothingTime;
      AUDIOLIB_STATUS status   = AUDIOLIB_effectBlend_set(_handle.get(), &kerSetArgs);
      errorCtx.remapXLIBError(status, "AUDIOLIB_effectBlend_set");
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool EffectBlend<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   const void *pSrc         = nullptr;
   size_t      requiredSize = 0U;

   switch (static_cast<EffectBlendParamId>(paramId)) {
   case EffectBlendParamId::kMix:
      pSrc         = &_tunableParams.mix;
      requiredSize = sizeof(float);
      break;
   case EffectBlendParamId::kMixType:
      pSrc         = &_tunableParams.mixType;
      requiredSize = sizeof(uint32_t);
      break;
   case EffectBlendParamId::kSmoothingTime:
      pSrc         = &_tunableParams.smoothingTime;
      requiredSize = sizeof(float);
      break;
   case EffectBlendParamId::kBypass:
      pSrc         = &_tunableParams.bypassMode;
      requiredSize = sizeof(uint32_t);
      break;
   case EffectBlendParamId::kAll:
      pSrc         = &_tunableParams;
      requiredSize = sizeof(EffectBlendTunableParams<T>);
      break;
   default:
      /* Nothing to do here */
      break;
   }

   if (size == nullptr) {
      errorCtx.setNullPointerError("EffectBlend::getParams", "size pointer is null");
   }
   else if (pSrc == nullptr) {
      errorCtx.setInvalidParameterError("EffectBlend::getParams", "Invalid paramId");
   }
   else {
      if (value == nullptr) {
         errorCtx.setNullPointerError("EffectBlend::getParams", "value pointer is null");
      }
      else if (*size < requiredSize) {
         errorCtx.setInvalidParameterError("EffectBlend::getParams", "Value size smaller than expected");
      }
      else {
         memcpy(value, pSrc, requiredSize);
      }
      *size = requiredSize;
   }

   return errorCtx.isSuccess();
}

template class EffectBlend<float>;
template class EffectBlend<double>;

} // namespace AUDIOLIB
} // namespace TISP
