// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_gainSmoothing.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

namespace {
constexpr uint32_t kGainUnitLinear = 0U;
constexpr uint32_t kGainUnitDb     = 1U;
constexpr float    kMaxFadeTimeMs  = 10000.0f;
// -120 dB, the dB range floor, for both fade types: a symmetric ramp cannot reach or start from 0, and the
// running gain a smooth fade leaves behind is where a later symmetric ramp starts
constexpr float kKernelGainFloor = 1.0e-6f;

// Range checks test "inside" so NaN, for which every comparison is false, fails them
// The kernel only takes linear gain; the dB range [-120, 60] matches the linear ceiling of 1000
bool gainToLinear(float gain, uint32_t gainUnit, float &linearGain) noexcept
{
   bool isValid = false;
   linearGain   = 0.0f;
   if (gainUnit == kGainUnitLinear) {
      isValid    = (gain >= 0.0f) && (gain <= 1000.0f);
      linearGain = gain;
   }
   else if (gainUnit == kGainUnitDb) {
      isValid    = (gain >= -120.0f) && (gain <= 60.0f);
      linearGain = std::pow(10.0f, gain / 20.0f);
   }
   else {
      /* Unknown unit: isValid stays false */
   }
   return isValid;
}
} // namespace

//! [TISP::GainSmoothing constructor]

template <typename T>
GainSmoothing<T>::GainSmoothing(const TISP_BufDescList              *pInputs,
                                const TISP_BufDescList              *pOutputs,
                                const GainSmoothingConfig           *pConfig,
                                const GainSmoothingTunableParams<T> *pDefaultTunableParams,
                                const char                          *nodeName,
                                uint32_t                             nodeId,
                                ErrorCtxt                           &errorCtx)
    : _in{}, _out{}, _config{}, _tunableParams{}
{
   float linearGain = 0.0f;
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("GainSmoothing constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("GainSmoothing constructor", "default params pointer pDefaultTunableParams is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "GainSmoothing constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "GainSmoothing constructor (outputs)", errorCtx)) {
      _in  = pInputs->pDesc[0];
      _out = pOutputs->pDesc[0];

      if (_out.isInterleave != _in.isInterleave) {
         errorCtx.setInvalidParameterError("GainSmoothing constructor", "output 0 layout must match input 0");
      }
      else if (!((_config.samplingRate >= 1.0f) && (_config.samplingRate <= 192000.0f))) {
         errorCtx.setInvalidParameterError("GainSmoothing constructor", "samplingRate is out of range");
      }
      else if (_tunableParams.bypassMode > 1U) {
         errorCtx.setInvalidParameterError("GainSmoothing constructor", "bypassMode is out of range");
      }
      else if (_config.gainUnit > kGainUnitDb) {
         errorCtx.setInvalidParameterError("GainSmoothing constructor", "gainUnit is out of range");
      }
      else if (!gainToLinear(_tunableParams.targetGain, _config.gainUnit, linearGain)) {
         errorCtx.setInvalidParameterError("GainSmoothing constructor", "targetGain is out of range");
      }
      else if (!((_tunableParams.fadeTime >= 0.0f) && (_tunableParams.fadeTime <= kMaxFadeTimeMs))) {
         errorCtx.setInvalidParameterError("GainSmoothing constructor", "fadeTime is out of range");
      }
      else if (_tunableParams.fadeType > 1U) {
         errorCtx.setInvalidParameterError("GainSmoothing constructor", "fadeType is out of range");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "width=%zu,height=%zu,isInterleave=%u",
                      _in.width, _in.height, static_cast<uint32_t>(_in.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      AUDIOLIB_gainSmoothing_InitArgs kerInitArgs;
      kerInitArgs.funcStyle     = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.samplingRate  = _config.samplingRate;
      kerInitArgs.isInterleaved = _in.isInterleave;
      // The kernel reads its ramp coefficients with vector loads: the handle must be 64-byte aligned
      _handle = handleAllocator().allocate64ByteAligned<char>(AUDIOLIB_gainSmoothing_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("GainSmoothing constructor", "failed to allocate gainSmoothing handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn  = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsOut = TISP_toAudiolibBufParams2D<T>(_out);
         AUDIOLIB_STATUS        status =
             AUDIOLIB_gainSmoothing_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_gainSmoothing_init_checkParams")) {
            status = AUDIOLIB_gainSmoothing_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         }
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_gainSmoothing_init")) {
            AUDIOLIB_gainSmoothing_SetArgs kerSetArgs;
            kerSetArgs.targetGain = std::max(linearGain, kKernelGainFloor);
            kerSetArgs.fadeTime   = _tunableParams.fadeTime;
            kerSetArgs.fadeType   = static_cast<uint8_t>(_tunableParams.fadeType);
            status                = AUDIOLIB_gainSmoothing_set(_handle.get(), &kerSetArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_gainSmoothing_set");
         }
      }
   }
}

template <typename T> void *GainSmoothing<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t GainSmoothing<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *GainSmoothing<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t GainSmoothing<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void GainSmoothing<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void GainSmoothing<T>::bypassCopy() noexcept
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

template <typename T> void GainSmoothing<T>::exec() noexcept
{
   if (_tunableParams.bypassMode != 0U) {
      bypassCopy();
   }
   else {
      AUDIOLIB_gainSmoothing_exec(_handle.get(), _in.pBuf, _out.pBuf);
   }
}

template <typename T>
bool GainSmoothing<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   GainSmoothingTunableParams<T> params     = _tunableParams;
   float                         linearGain = 0.0f;

   if (value == nullptr) {
      errorCtx.setNullPointerError("GainSmoothing::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<GainSmoothingParamId>(paramId)) {
      case GainSmoothingParamId::kTargetGain: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("GainSmoothing::setParams",
                                              "Value size smaller than expected for kTargetGain");
         }
         else {
            // Linear or dB per _config.gainUnit: gainToLinear() checks the range for that unit
            float targetGain = 0.0f;
            (void) memcpy(&targetGain, value, sizeof(float));
            if (!gainToLinear(targetGain, _config.gainUnit, linearGain)) {
               errorCtx.setInvalidParameterError("GainSmoothing::setParams", "targetGain is out of range");
            }
            else {
               params.targetGain = targetGain;
            }
         }
         break;
      }
      case GainSmoothingParamId::kFadeTime: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("GainSmoothing::setParams",
                                              "Value size smaller than expected for kFadeTime");
         }
         else {
            float fadeTime = 0.0f;
            (void) memcpy(&fadeTime, value, sizeof(float));
            if (!((fadeTime >= 0.0f) && (fadeTime <= kMaxFadeTimeMs))) {
               errorCtx.setInvalidParameterError("GainSmoothing::setParams", "fadeTime is out of range");
            }
            else {
               params.fadeTime = fadeTime;
            }
         }
         break;
      }
      case GainSmoothingParamId::kFadeType: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("GainSmoothing::setParams",
                                              "Value size smaller than expected for kFadeType");
         }
         else {
            uint32_t fadeType = 0U;
            (void) memcpy(&fadeType, value, sizeof(uint32_t));
            if (fadeType > 1U) {
               errorCtx.setInvalidParameterError("GainSmoothing::setParams", "fadeType is out of range");
            }
            else {
               params.fadeType = fadeType;
            }
         }
         break;
      }
      case GainSmoothingParamId::kBypass: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("GainSmoothing::setParams",
                                              "Value size smaller than expected for kBypass");
         }
         else {
            uint32_t bypassMode = 0U;
            (void) memcpy(&bypassMode, value, sizeof(uint32_t));
            if (bypassMode > 1U) {
               errorCtx.setInvalidParameterError("GainSmoothing::setParams", "bypassMode is out of range");
            }
            else {
               params.bypassMode = bypassMode;
            }
         }
         break;
      }
      case GainSmoothingParamId::kAll: {
         const GainSmoothingTunableParams<T> *pParams = static_cast<const GainSmoothingTunableParams<T> *>(value);
         if (size < sizeof(GainSmoothingTunableParams<T>)) {
            errorCtx.setInvalidParameterError("GainSmoothing::setParams", "Value size smaller than expected for kAll");
         }
         else if (pParams->bypassMode > 1U) {
            errorCtx.setInvalidParameterError("GainSmoothing::setParams", "bypassMode is out of range");
         }
         else if (!gainToLinear(pParams->targetGain, _config.gainUnit, linearGain)) {
            errorCtx.setInvalidParameterError("GainSmoothing::setParams", "targetGain is out of range");
         }
         else if (!((pParams->fadeTime >= 0.0f) && (pParams->fadeTime <= kMaxFadeTimeMs))) {
            errorCtx.setInvalidParameterError("GainSmoothing::setParams", "fadeTime is out of range");
         }
         else if (pParams->fadeType > 1U) {
            errorCtx.setInvalidParameterError("GainSmoothing::setParams", "fadeType is out of range");
         }
         else {
            params.bypassMode = pParams->bypassMode;
            params.targetGain = pParams->targetGain;
            params.fadeTime   = pParams->fadeTime;
            params.fadeType   = pParams->fadeType;
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("GainSmoothing::setParams", "Invalid paramId");
         break;
      }
   }

   // Bypass is node local state: the kernel never sees it, so the next exec() ramps from the running gain to targetGain
   if (errorCtx.isSuccess()) {
      if (paramId != static_cast<uint16_t>(GainSmoothingParamId::kBypass)) {
         // The stored targetGain was range-checked when set; the kernel needs it in linear
         (void) gainToLinear(params.targetGain, _config.gainUnit, linearGain);
         AUDIOLIB_gainSmoothing_SetArgs kerSetArgs;
         kerSetArgs.targetGain        = std::max(linearGain, kKernelGainFloor);
         kerSetArgs.fadeTime          = params.fadeTime;
         kerSetArgs.fadeType          = static_cast<uint8_t>(params.fadeType);
         const AUDIOLIB_STATUS status = AUDIOLIB_gainSmoothing_set(_handle.get(), &kerSetArgs);
         errorCtx.remapXLIBError(status, "AUDIOLIB_gainSmoothing_set");
      }
      if (errorCtx.isSuccess()) {
         _tunableParams = params;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool GainSmoothing<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = 0U;
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("GainSmoothing::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<GainSmoothingParamId>(paramId)) {
      case GainSmoothingParamId::kTargetGain:
         expectedSize = sizeof(_tunableParams.targetGain);
         pSrc         = &_tunableParams.targetGain;
         break;
      case GainSmoothingParamId::kFadeTime:
         expectedSize = sizeof(_tunableParams.fadeTime);
         pSrc         = &_tunableParams.fadeTime;
         break;
      case GainSmoothingParamId::kFadeType:
         expectedSize = sizeof(_tunableParams.fadeType);
         pSrc         = &_tunableParams.fadeType;
         break;
      case GainSmoothingParamId::kBypass:
         expectedSize = sizeof(_tunableParams.bypassMode);
         pSrc         = &_tunableParams.bypassMode;
         break;
      case GainSmoothingParamId::kAll:
         expectedSize = sizeof(GainSmoothingTunableParams<T>);
         pSrc         = &_tunableParams;
         break;
      default:
         errorCtx.setInvalidParameterError("GainSmoothing::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("GainSmoothing::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("GainSmoothing::getParams", "Value size smaller than expected");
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

template class GainSmoothing<float>;

} // namespace AUDIOLIB
} // namespace TISP
