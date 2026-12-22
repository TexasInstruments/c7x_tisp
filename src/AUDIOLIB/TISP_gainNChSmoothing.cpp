// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_gainNChSmoothing.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

namespace {
constexpr uint32_t kGainUnitDb = 1U; // 0 is linear
constexpr float    kMinGainDb  = -120.0f;
constexpr float    kMaxGainDb  = 60.0f;
} // namespace

template <typename T>
GainNChSmoothing<T>::GainNChSmoothing(const TISP_BufDescList                 *pInputs,
                                      const TISP_BufDescList                 *pOutputs,
                                      const GainNChSmoothingConfig           *pConfig,
                                      const GainNChSmoothingTunableParams<T> *pDefaultTunableParams,
                                      const char                             *nodeName,
                                      uint32_t                                nodeId,
                                      ErrorCtxt                              &errorCtx)
    : _in{}, _out{}, _config{}, _tunableParams{}, _numChannels(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("GainNChSmoothing constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("GainNChSmoothing constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else if (pDefaultTunableParams->pGains == nullptr) {
      errorCtx.setNullPointerError("GainNChSmoothing constructor", "pointer pDefaultTunableParams->pGains is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "GainNChSmoothing constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "GainNChSmoothing constructor (outputs)", errorCtx)) {
      _in          = pInputs->pDesc[0];
      _out         = pOutputs->pDesc[0];
      _numChannels = (_in.isInterleave == 1U) ? _in.width : _in.height;

      if (_out.isInterleave != _in.isInterleave) {
         errorCtx.setInvalidParameterError("GainNChSmoothing constructor", "output 0 layout must match input 0");
      }
      else if ((_config.samplingRate < 1.0f) || (_config.samplingRate > 192000.0f)) {
         errorCtx.setInvalidParameterError("GainNChSmoothing constructor", "samplingRate is out of range");
      }
      else if (_config.gainUnit > kGainUnitDb) {
         errorCtx.setInvalidParameterError("GainNChSmoothing constructor", "gainUnit is out of range");
      }
      else {
         (void) checkTunableParams(_tunableParams, "GainNChSmoothing constructor", errorCtx);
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
         errorCtx.setMemoryError("GainNChSmoothing constructor", "failed to allocate gainNChSmoothing handle");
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
            // Every channel fades to its gain over the configured fadeTime
            setKernelParams(_tunableParams, errorCtx);
         }
      }
   }
}

template <typename T>
bool GainNChSmoothing<T>::checkTunableParams(const GainNChSmoothingTunableParams<T> &params,
                                             const char                             *funcName,
                                             ErrorCtxt                              &errorCtx) noexcept
{
   if (params.bypassMode > 1U) {
      errorCtx.setInvalidParameterError(funcName, "bypassMode is out of range");
   }
   else if (params.pGains == nullptr) {
      errorCtx.setNullPointerError(funcName, "pointer pGains is null");
   }
   else if ((params.fadeTime < 0.0f) || (params.fadeTime > 10000.0f)) {
      errorCtx.setInvalidParameterError(funcName, "fadeTime is out of range");
   }
   else if (params.fadeType > 1U) {
      errorCtx.setInvalidParameterError(funcName, "fadeType is out of range");
   }
   else if (_config.gainUnit == kGainUnitDb) {
      // Tests "inside" the range so NaN fails it
      for (size_t ch = 0U; ch < _numChannels; ch++) {
         if (!((params.pGains[ch] >= kMinGainDb) && (params.pGains[ch] <= kMaxGainDb))) {
            errorCtx.setInvalidParameterError(funcName, "dB gain is out of range");
            break;
         }
      }
   }
   else {
      /* Nothing to do here */
   }

   return errorCtx.isSuccess();
}

template <typename T>
void GainNChSmoothing<T>::setKernelParams(const GainNChSmoothingTunableParams<T> &params, ErrorCtxt &errorCtx) noexcept
{
   // The kernel copies the gains into its handle, so the linear copy can live on the stack
   float linearGains[AUDIOLIB_GAINNCHSMOOTHING_MAX_NUM_CHANNELS];

   AUDIOLIB_gainNChSmoothing_SetArgs kerSetArgs;
   kerSetArgs.gain = params.pGains;
   if (_config.gainUnit == kGainUnitDb) {
      for (size_t ch = 0U; ch < _numChannels; ch++) {
         linearGains[ch] = std::pow(10.0f, params.pGains[ch] / 20.0f);
      }
      kerSetArgs.gain = linearGains;
   }
   kerSetArgs.fadeTime    = params.fadeTime;
   kerSetArgs.fadeType    = static_cast<uint8_t>(params.fadeType);
   AUDIOLIB_STATUS status = AUDIOLIB_gainNChSmoothing_set(_handle.get(), &kerSetArgs);
   errorCtx.remapXLIBError(status, "AUDIOLIB_gainNChSmoothing_set");
}

template <typename T>
void GainNChSmoothing<T>::applyTunableParams(const GainNChSmoothingTunableParams<T> &params,
                                             ErrorCtxt                              &errorCtx) noexcept
{
   setKernelParams(params, errorCtx);

   // Only an accepted update reaches the node's gain array: a rejected one leaves it unchanged
   if (errorCtx.isSuccess()) {
      float *pGains = _tunableParams.pGains;
      if (params.pGains != pGains) {
         (void) memcpy(pGains, params.pGains, _numChannels * sizeof(float));
      }
      _tunableParams        = params;
      _tunableParams.pGains = pGains;
   }
}

template <typename T> void *GainNChSmoothing<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t GainNChSmoothing<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *GainNChSmoothing<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t GainNChSmoothing<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void GainNChSmoothing<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void GainNChSmoothing<T>::bypassCopy() noexcept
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

template <typename T> void GainNChSmoothing<T>::exec() noexcept
{
   if (_tunableParams.bypassMode != 0U) {
      bypassCopy();
   }
   else {
      AUDIOLIB_gainNChSmoothing_exec(_handle.get(), _in.pBuf, _out.pBuf);
   }
}

template <typename T>
bool GainNChSmoothing<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   GainNChSmoothingTunableParams<T> params = _tunableParams;

   if (value == nullptr) {
      errorCtx.setNullPointerError("GainNChSmoothing::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<GainNChSmoothingParamId>(paramId)) {
      case GainNChSmoothingParamId::kBypass: {
         if (size < sizeof(params.bypassMode)) {
            errorCtx.setInvalidParameterError("GainNChSmoothing::setParams",
                                              "Value size smaller than expected for kBypass");
         }
         else {
            (void) memcpy(&params.bypassMode, value, sizeof(params.bypassMode));
         }
         break;
      }
      case GainNChSmoothingParamId::kGains: {
         if (size < (_numChannels * sizeof(float))) {
            errorCtx.setInvalidParameterError("GainNChSmoothing::setParams",
                                              "Value size smaller than expected for kGains");
         }
         else {
            params.pGains = static_cast<float *>(value);
         }
         break;
      }
      case GainNChSmoothingParamId::kFadeTime: {
         if (size < sizeof(params.fadeTime)) {
            errorCtx.setInvalidParameterError("GainNChSmoothing::setParams",
                                              "Value size smaller than expected for kFadeTime");
         }
         else {
            (void) memcpy(&params.fadeTime, value, sizeof(params.fadeTime));
         }
         break;
      }
      case GainNChSmoothingParamId::kFadeType: {
         if (size < sizeof(params.fadeType)) {
            errorCtx.setInvalidParameterError("GainNChSmoothing::setParams",
                                              "Value size smaller than expected for kFadeType");
         }
         else {
            (void) memcpy(&params.fadeType, value, sizeof(params.fadeType));
         }
         break;
      }
      case GainNChSmoothingParamId::kAll: {
         if (size < sizeof(GainNChSmoothingTunableParams<T>)) {
            errorCtx.setInvalidParameterError("GainNChSmoothing::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else {
            params = *static_cast<const GainNChSmoothingTunableParams<T> *>(value);
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("GainNChSmoothing::setParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess() && checkTunableParams(params, "GainNChSmoothing::setParams", errorCtx)) {
      if (static_cast<GainNChSmoothingParamId>(paramId) == GainNChSmoothingParamId::kBypass) {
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
bool GainNChSmoothing<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = 0U;
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("GainNChSmoothing::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<GainNChSmoothingParamId>(paramId)) {
      case GainNChSmoothingParamId::kBypass:
         expectedSize = sizeof(_tunableParams.bypassMode);
         pSrc         = &_tunableParams.bypassMode;
         break;
      case GainNChSmoothingParamId::kGains:
         expectedSize = _numChannels * sizeof(float);
         pSrc         = _tunableParams.pGains;
         break;
      case GainNChSmoothingParamId::kFadeTime:
         expectedSize = sizeof(_tunableParams.fadeTime);
         pSrc         = &_tunableParams.fadeTime;
         break;
      case GainNChSmoothingParamId::kFadeType:
         expectedSize = sizeof(_tunableParams.fadeType);
         pSrc         = &_tunableParams.fadeType;
         break;
      case GainNChSmoothingParamId::kAll:
         expectedSize = sizeof(GainNChSmoothingTunableParams<T>);
         break;
      default:
         errorCtx.setInvalidParameterError("GainNChSmoothing::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("GainNChSmoothing::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("GainNChSmoothing::getParams", "Value size smaller than expected");
      }
      else if (static_cast<GainNChSmoothingParamId>(paramId) == GainNChSmoothingParamId::kAll) {
         GainNChSmoothingTunableParams<T> *pParams = static_cast<GainNChSmoothingTunableParams<T> *>(value);
         if (pParams->pGains == nullptr) {
            errorCtx.setNullPointerError("GainNChSmoothing::getParams", "pointer pGains is null");
         }
         else {
            float *pGains = pParams->pGains;
            if (pGains != _tunableParams.pGains) {
               (void) memcpy(pGains, _tunableParams.pGains, _numChannels * sizeof(float));
            }
            *pParams        = _tunableParams;
            pParams->pGains = pGains;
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

template class GainNChSmoothing<float>;

} // namespace AUDIOLIB
} // namespace TISP
