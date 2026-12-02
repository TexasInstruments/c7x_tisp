// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_smoothedDelayNChannel.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

static_assert(kSmoothedDelayNChannelMaxChannels == static_cast<size_t>(AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_NUM_CHANNELS),
              "node channel limit must match the kernel");
static_assert(sizeof(float) == sizeof(uint32_t), "a delay is 4 bytes in either unit");

namespace {
// The kernel takes any finite value >= 0; the upper bound only rejects values that are clearly unit mistakes.
constexpr float kMaxSmoothingTimeMs = 10000.0f;

bool isValidSmoothingTime(float smoothingTime) noexcept
{
   return std::isfinite(smoothingTime) && (smoothingTime >= 0.0f) && (smoothingTime <= kMaxSmoothingTimeMs);
}

// Floors like TISP_delay; double math keeps exact products such as 1.5 ms * 48000 Hz from landing one sample short
double msToSamples(float ms, int32_t samplingRate) noexcept
{
   return std::floor((static_cast<double>(ms) * static_cast<double>(samplingRate)) / 1000.0);
}
} // namespace

//! [TISP::SmoothedDelayNChannel constructor]

template <typename T>
SmoothedDelayNChannel<T>::SmoothedDelayNChannel(const TISP_BufDescList                      *pInputs,
                                                const TISP_BufDescList                      *pOutputs,
                                                const TISP_BufDescList                      *pStates,
                                                void                                        *pScratch,
                                                size_t                                       scratchBytes,
                                                const SmoothedDelayNChannelConfig           *pConfig,
                                                const SmoothedDelayNChannelTunableParams<T> *pDefaultTunableParams,
                                                const char                                  *nodeName,
                                                uint32_t                                     nodeId,
                                                ErrorCtxt                                   &errorCtx)
    : _in{}, _out{}, _state{}, _scratch(pScratch), _config{}, _numChannels(0U), _smoothingTime(0.0f), _bypassMode(0U),
      _maxDelay(0U), _delaySamples{}, _delayUser{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayNChannel constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayNChannel constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else if (pScratch == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayNChannel constructor", "scratch pointer pScratch is null");
   }
   else if (pConfig->mode > 1U) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor", "mode must be either zero or one");
   }
   else if (pConfig->delayUnit > 1U) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor", "delayUnit must be either zero or one");
   }
   else if ((pConfig->samplingRate < 1) || (pConfig->samplingRate > 192000)) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor", "samplingRate is out of range");
   }
   else if ((pConfig->delayUnit == 0U) &&
            (pConfig->maxDelaySamples > static_cast<uint32_t>(AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_DELAY))) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor",
                                        "maxDelaySamples must not exceed AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_DELAY");
   }
   else if ((pConfig->delayUnit == 1U) && (!(std::isfinite(pConfig->maxDelayMs) && (pConfig->maxDelayMs >= 0.0f)))) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor",
                                        "maxDelayMs must be finite and non-negative");
   }
   else if ((pConfig->delayUnit == 1U) && (msToSamples(pConfig->maxDelayMs, pConfig->samplingRate) >
                                           static_cast<double>(AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_DELAY))) {
      errorCtx.setInvalidParameterError(
          "SmoothedDelayNChannel constructor",
          "maxDelayMs in samples must not exceed AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_DELAY");
   }
   else if (!isValidSmoothingTime(pDefaultTunableParams->smoothingTime)) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor", "smoothingTime is out of range");
   }
   else if (pDefaultTunableParams->bypassMode > 1U) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor", "bypassMode is out of range");
   }
   else {
      _config   = *pConfig;
      _maxDelay = (_config.delayUnit == 1U)
                      ? static_cast<uint32_t>(msToSamples(_config.maxDelayMs, _config.samplingRate))
                      : _config.maxDelaySamples;
      _smoothingTime = pDefaultTunableParams->smoothingTime;
      _bypassMode    = pDefaultTunableParams->bypassMode;
   }

   // Buffer checks (skipped once an error is set): one input, one output, and one delay state
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "SmoothedDelayNChannel constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "SmoothedDelayNChannel constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, 1U, 1U, "SmoothedDelayNChannel constructor (states)", errorCtx)) {
      _in    = pInputs->pDesc[0];
      _out   = pOutputs->pDesc[0];
      _state = pStates->pDesc[0];

      // Channels are columns when interleaved, rows otherwise
      _numChannels = (_in.isInterleave == 1U) ? _in.width : _in.height;

      // In and out are separate objects, so relational pointer compares are undefined; compare addresses instead
      const uintptr_t inBegin  = reinterpret_cast<uintptr_t>(_in.pBuf);  // NOLINT(MISRA.CAST.PTR_TO_INT)
      const uintptr_t outBegin = reinterpret_cast<uintptr_t>(_out.pBuf); // NOLINT(MISRA.CAST.PTR_TO_INT)
      const uintptr_t inEnd    = inBegin + (_in.pitchBytes * _in.height);
      const uintptr_t outEnd   = outBegin + (_out.pitchBytes * _out.height);

      if (_in.isInterleave != _out.isInterleave) {
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor",
                                           "input and output interleave must match");
      }
      else if ((_in.width != _out.width) || (_in.height != _out.height)) {
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor",
                                           "output width and height must match the input");
      }
      else if ((_numChannels == 0U) || (_numChannels > kSmoothedDelayNChannelMaxChannels)) {
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor",
                                           "number of channels must be 1 to kSmoothedDelayNChannelMaxChannels");
      }
      else if (_state.height < _numChannels) {
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor",
                                           "delay state must have one row per channel");
      }
      else if (_in.pBuf == _out.pBuf) {
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor", "in-place operation is not supported");
      }
      else if ((inBegin < outEnd) && (outBegin < inEnd)) {
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor",
                                           "input and output buffers must not overlap");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess() && (pDefaultTunableParams->pDelay != nullptr) &&
       validateAndConvertDelays(pDefaultTunableParams->pDelay, _delaySamples.data(),
                                "SmoothedDelayNChannel constructor", errorCtx)) {
      (void) memcpy(_delayUser.data(), pDefaultTunableParams->pDelay, _numChannels * sizeof(uint32_t));
   }

   if (errorCtx.isSuccess()) {
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,height=%zu,widthD=%zu,heightD=%zu,maxDelay=%u,mode=%u,isInterleave=%u,"
                      "delayUnit=%u",
                      _in.width, _in.height, _state.width, _state.height, _maxDelay, _config.mode,
                      static_cast<uint32_t>(_in.isInterleave), _config.delayUnit);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /*************************************************************************************/
      /* Initialize data structures required by AUDIOLIB_smoothedDelayNChannel from AUDIOLIB */
      /*************************************************************************************/
      AUDIOLIB_smoothedDelayNChannel_InitArgs kerInitArgs = {};
      kerInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.interleave   = _in.isInterleave;
      kerInitArgs.mode         = _config.mode;
      kerInitArgs.samplingRate = _config.samplingRate;
      kerInitArgs.maxDelay     = _maxDelay;

      _handle =
          make_unique_handle<char>(static_cast<size_t>(AUDIOLIB_smoothedDelayNChannel_getHandleSize(&kerInitArgs)));
      if (_handle.get() == nullptr) {
         errorCtx.setMemoryError("SmoothedDelayNChannel constructor",
                                 "failed to allocate smoothedDelayNChannel handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn    = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsDelay = TISP_toAudiolibBufParams2D<T>(_state);
         AUDIOLIB_bufParams2D_t bufParamsOut   = TISP_toAudiolibBufParams2D<T>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/
         AUDIOLIB_STATUS status = AUDIOLIB_smoothedDelayNChannel_init_checkParams(
             _handle.get(), &bufParamsIn, &bufParamsDelay, &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from AUDIOLIB for smoothedDelayNChannel to set SE/SA params */
         /******************************************************************************/
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayNChannel_init_checkParams")) {
            status = AUDIOLIB_smoothedDelayNChannel_init(_handle.get(), &bufParamsIn, &bufParamsDelay, &bufParamsOut,
                                                         &kerInitArgs);
         }
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayNChannel_init")) {
            const int32_t needBytes = AUDIOLIB_smoothedDelayNChannel_getScratchSize(_handle.get());
            if ((needBytes < 0) || (scratchBytes < static_cast<size_t>(needBytes))) {
               errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor",
                                                 "scratchBytes is smaller than the kernel scratch size");
            }
            else {
               // Smoothing time 0 snaps the kernel to the default delays, so the node does not fade in from 0
               AUDIOLIB_smoothedDelayNChannel_SetArgs kerSetArgs = {};
               kerSetArgs.delay         = _delaySamples.data();
               kerSetArgs.smoothingTime = 0.0f;
               status                   = AUDIOLIB_smoothedDelayNChannel_set(_handle.get(), &kerSetArgs);
               if (errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayNChannel_set")) {
                  SmoothedDelayNChannelTunableParams<T> params;
                  params.bypassMode    = _bypassMode;
                  params.pDelay        = _delayUser.data();
                  params.smoothingTime = _smoothingTime;
                  applyTunableParams(params, _delaySamples.data(), errorCtx);
               }
               cleanInternalBuffers();
            }
         }
      }
   }
}

template <typename T>
bool SmoothedDelayNChannel<T>::validateAndConvertDelays(const void *pDelay,
                                                        uint32_t   *pDelaySamples,
                                                        const char *funcName,
                                                        ErrorCtxt  &errorCtx) noexcept
{
   // memcpy reads each value: the caller's array may be unaligned and its type follows delayUnit
   const uint8_t *pBytes = static_cast<const uint8_t *>(pDelay);

   // The error state ends the loop at the first bad delay, so it needs no break (MISRA 6-5-6)
   for (size_t ch = 0U; (ch < _numChannels) && errorCtx.isSuccess(); ch++) {
      if (_config.delayUnit == 0U) {
         // A float passed by mistake reads as at least 0x00800000 here, so the maxDelay check rejects it
         uint32_t delay = 0U;
         (void) memcpy(&delay, &pBytes[ch * sizeof(uint32_t)], sizeof(delay)); // NOLINT(MISRA.PTR.ARITH)
         if (delay > _maxDelay) {
            errorCtx.setInvalidParameterError(funcName, "a delay exceeds the max delay");
         }
         else {
            pDelaySamples[ch] = delay; // NOLINT(MISRA.PTR.ARITH)
         }
      }
      else {
         float delayMs = 0.0f;
         (void) memcpy(&delayMs, &pBytes[ch * sizeof(float)], sizeof(delayMs)); // NOLINT(MISRA.PTR.ARITH)
         // isnormal rejects NaN, inf and subnormals; a uint32_t passed by mistake reads as a subnormal
         if (!((delayMs == 0.0f) || (std::isnormal(delayMs) && (delayMs > 0.0f)))) {
            errorCtx.setInvalidParameterError(funcName, "a delay in ms must be finite, non-negative and normal");
         }
         else {
            const double samples = msToSamples(delayMs, _config.samplingRate);
            if (samples > static_cast<double>(_maxDelay)) {
               errorCtx.setInvalidParameterError(funcName, "a delay exceeds the max delay");
            }
            else {
               pDelaySamples[ch] = static_cast<uint32_t>(samples); // NOLINT(MISRA.PTR.ARITH)
            }
         }
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
void SmoothedDelayNChannel<T>::applyTunableParams(const SmoothedDelayNChannelTunableParams<T> &params,
                                                  uint32_t                                    *pDelaySamples,
                                                  ErrorCtxt                                   &errorCtx) noexcept
{
   AUDIOLIB_smoothedDelayNChannel_SetArgs kerSetArgs = {};
   kerSetArgs.delay                                  = pDelaySamples;
   kerSetArgs.smoothingTime                          = params.smoothingTime;
   AUDIOLIB_STATUS status                            = AUDIOLIB_smoothedDelayNChannel_set(_handle.get(), &kerSetArgs);
   (void) errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayNChannel_set");

   // Only an accepted update reaches the node's delay arrays: a rejected one leaves them unchanged
   if (errorCtx.isSuccess()) {
      if (pDelaySamples != _delaySamples.data()) {
         (void) memcpy(_delaySamples.data(), pDelaySamples, _numChannels * sizeof(uint32_t));
      }
      if (params.pDelay != _delayUser.data()) {
         (void) memcpy(_delayUser.data(), params.pDelay, _numChannels * sizeof(uint32_t));
      }
      _smoothingTime = params.smoothingTime;
      _bypassMode    = params.bypassMode;
   }
}

template <typename T> void *SmoothedDelayNChannel<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _in.pBuf : nullptr;
}

template <typename T> void *SmoothedDelayNChannel<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _out.pBuf : nullptr;
}

template <typename T> size_t SmoothedDelayNChannel<T>::getNumInputs() const noexcept { return 1U; }

template <typename T> size_t SmoothedDelayNChannel<T>::getNumOutputs() const noexcept { return 1U; }

template <typename T> void SmoothedDelayNChannel<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T>
bool SmoothedDelayNChannel<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   SmoothedDelayNChannelTunableParams<T> params;
   params.bypassMode    = _bypassMode;
   params.pDelay        = _delayUser.data();
   params.smoothingTime = _smoothingTime;
   std::array<uint32_t, kSmoothedDelayNChannelMaxChannels> newDelaySamples = _delaySamples;

   if (value == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayNChannel::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<SmoothedDelayNChannelParamId>(paramId)) {
      case SmoothedDelayNChannelParamId::kBypass: {
         if (size < sizeof(params.bypassMode)) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams",
                                              "Value size smaller than expected for kBypass");
         }
         else {
            uint32_t bypassMode = 0U;
            (void) memcpy(&bypassMode, value, sizeof(uint32_t));
            if (bypassMode > 1U) {
               errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams", "bypassMode is out of range");
            }
            else {
               params.bypassMode = bypassMode;
            }
         }
         break;
      }
      case SmoothedDelayNChannelParamId::kDelay: {
         if (size < (_numChannels * sizeof(uint32_t))) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams",
                                              "Value size smaller than expected for kDelay");
         }
         else if (validateAndConvertDelays(value, newDelaySamples.data(), "SmoothedDelayNChannel::setParams",
                                           errorCtx)) {
            params.pDelay = value;
         }
         else {
            /* Error already reported by validateAndConvertDelays */
         }
         break;
      }
      case SmoothedDelayNChannelParamId::kSmoothingTime: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams",
                                              "Value size smaller than expected for kSmoothingTime");
         }
         else {
            float smoothingTime = 0.0f;
            (void) memcpy(&smoothingTime, value, sizeof(float));
            if (!isValidSmoothingTime(smoothingTime)) {
               errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams", "smoothingTime is out of range");
            }
            else {
               params.smoothingTime = smoothingTime;
            }
         }
         break;
      }
      case SmoothedDelayNChannelParamId::kAll: {
         const SmoothedDelayNChannelTunableParams<T> *pParams =
             static_cast<const SmoothedDelayNChannelTunableParams<T> *>(value);
         if (size < sizeof(SmoothedDelayNChannelTunableParams<T>)) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else if (pParams->bypassMode > 1U) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams", "bypassMode is out of range");
         }
         else if (pParams->pDelay == nullptr) {
            errorCtx.setNullPointerError("SmoothedDelayNChannel::setParams", "delay pointer pDelay is null");
         }
         else if (!isValidSmoothingTime(pParams->smoothingTime)) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams", "smoothingTime is out of range");
         }
         else if (validateAndConvertDelays(pParams->pDelay, newDelaySamples.data(), "SmoothedDelayNChannel::setParams",
                                           errorCtx)) {
            params = *pParams;
         }
         else {
            /* Error already reported by validateAndConvertDelays */
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams", "Invalid paramId");
         break;
      }
   }

   // The kernel holds the cross-fade: hand it the new values, so the next exec() fades to the new delays
   if (errorCtx.isSuccess()) {
      const uint32_t prevBypassMode = _bypassMode;
      if (paramId != static_cast<uint16_t>(SmoothedDelayNChannelParamId::kBypass)) {
         applyTunableParams(params, newDelaySamples.data(), errorCtx);
      }
      else {
         _bypassMode = params.bypassMode;
      }
      // Leaving bypass: the delay history is stale, so resume from a cold start
      if (errorCtx.isSuccess() && (prevBypassMode != 0U) && (_bypassMode == 0U)) {
         cleanInternalBuffers();
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool SmoothedDelayNChannel<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   const size_t delayBytes   = _numChannels * sizeof(uint32_t);
   size_t       expectedSize = 0U;
   const void  *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayNChannel::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<SmoothedDelayNChannelParamId>(paramId)) {
      case SmoothedDelayNChannelParamId::kBypass:
         expectedSize = sizeof(_bypassMode);
         pSrc         = &_bypassMode;
         break;
      case SmoothedDelayNChannelParamId::kDelay:
         expectedSize = delayBytes;
         pSrc         = _delayUser.data();
         break;
      case SmoothedDelayNChannelParamId::kSmoothingTime:
         expectedSize = sizeof(_smoothingTime);
         pSrc         = &_smoothingTime;
         break;
      case SmoothedDelayNChannelParamId::kAll:
         expectedSize = sizeof(SmoothedDelayNChannelTunableParams<T>);
         break;
      default:
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("SmoothedDelayNChannel::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel::getParams", "Value size smaller than expected");
      }
      else if (static_cast<SmoothedDelayNChannelParamId>(paramId) == SmoothedDelayNChannelParamId::kAll) {
         SmoothedDelayNChannelTunableParams<T> *pParams = static_cast<SmoothedDelayNChannelTunableParams<T> *>(value);
         if (pParams->pDelay == nullptr) {
            errorCtx.setNullPointerError("SmoothedDelayNChannel::getParams", "delay pointer pDelay is null");
         }
         else {
            (void) memcpy(pParams->pDelay, _delayUser.data(), delayBytes);
            pParams->smoothingTime = _smoothingTime;
            pParams->bypassMode    = _bypassMode;
         }
      }
      else {
         (void) memcpy(value, pSrc, expectedSize);
      }
      *size = expectedSize;
   }

   return errorCtx.isSuccess();
}

template <typename T> void SmoothedDelayNChannel<T>::bypassCopy() noexcept
{
   const size_t rowBytes = _in.width * sizeof(T);

   if ((_in.pitchBytes == rowBytes) && (_out.pitchBytes == rowBytes)) {
      (void) memcpy(_out.pBuf, _in.pBuf, rowBytes * _in.height);
   }
   else {
      uint8_t       *pDst = static_cast<uint8_t *>(_out.pBuf);
      const uint8_t *pSrc = static_cast<const uint8_t *>(_in.pBuf);

      for (size_t i = 0U; i < _in.height; i++) {
         (void) memcpy(&pDst[i * _out.pitchBytes], &pSrc[i * _in.pitchBytes], rowBytes); // NOLINT(MISRA.PTR.ARITH)
      }
   }
}

template <typename T> void SmoothedDelayNChannel<T>::exec() noexcept
{
   if (_bypassMode != 0U) {
      bypassCopy();
   }
   else {
      AUDIOLIB_smoothedDelayNChannel_exec(_handle.get(), _in.pBuf, _state.pBuf, _out.pBuf, _scratch);
   }
}

template <typename T> void SmoothedDelayNChannel<T>::cleanInternalBuffers() noexcept
{
   // Linear rows shift through the whole stride and circular rings wrap over it, so every row is live to its pitch
   if ((_state.pBuf != nullptr) && (_state.height > 0U)) {
      (void) memset(_state.pBuf, 0, _state.height * _state.pitchBytes);
   }
}

template class SmoothedDelayNChannel<float>;
template class SmoothedDelayNChannel<double>;

} // namespace AUDIOLIB
} // namespace TISP
