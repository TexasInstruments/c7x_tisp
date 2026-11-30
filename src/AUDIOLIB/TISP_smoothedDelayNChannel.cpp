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

namespace {
// The kernel takes any finite value >= 0; the upper bound only rejects values that are clearly unit mistakes.
constexpr float kMaxSmoothingTimeMs = 10000.0f;

bool isValidSmoothingTime(float smoothingTime) noexcept
{
   return std::isfinite(smoothingTime) && (smoothingTime >= 0.0f) && (smoothingTime <= kMaxSmoothingTimeMs);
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
    : _in{}, _out{}, _state{}, _scratch(pScratch), _config{}, _numChannels(0U), _smoothingTime(0.0f), _delay{}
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
   else if (pConfig->maxDelay > static_cast<uint32_t>(AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_DELAY)) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor",
                                        "maxDelay must not exceed AUDIOLIB_SMOOTHEDDELAYNCHANNEL_MAX_DELAY");
   }
   else if ((pConfig->samplingRate < 1) || (pConfig->samplingRate > 192000)) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor", "samplingRate is out of range");
   }
   else if (!isValidSmoothingTime(pDefaultTunableParams->smoothingTime)) {
      errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor", "smoothingTime is out of range");
   }
   else {
      _config        = *pConfig;
      _smoothingTime = pDefaultTunableParams->smoothingTime;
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

   if (errorCtx.isSuccess() && (pDefaultTunableParams->pDelay != nullptr)) {
      for (size_t ch = 0U; ch < _numChannels; ch++) {
         if (pDefaultTunableParams->pDelay[ch] > _config.maxDelay) { // NOLINT(MISRA.PTR.ARITH)
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel constructor", "a delay exceeds maxDelay");
            break;
         }
      }
   }

   if (errorCtx.isSuccess()) {
      if (pDefaultTunableParams->pDelay != nullptr) {
         (void) memcpy(_delay.data(), pDefaultTunableParams->pDelay, _numChannels * sizeof(uint32_t));
      }

      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,height=%zu,widthD=%zu,heightD=%zu,maxDelay=%u,mode=%u,isInterleave=%u", _in.width,
                      _in.height, _state.width, _state.height, _config.maxDelay, _config.mode,
                      static_cast<uint32_t>(_in.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /*************************************************************************************/
      /* Initialize data structures required by AUDIOLIB_smoothedDelayNChannel from AUDIOLIB */
      /*************************************************************************************/
      AUDIOLIB_smoothedDelayNChannel_InitArgs kerInitArgs = {};
      kerInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.interleave   = _in.isInterleave;
      kerInitArgs.mode         = _config.mode;
      kerInitArgs.samplingRate = _config.samplingRate;
      kerInitArgs.maxDelay     = _config.maxDelay;

      _handle =
          make_unique_handle<char>(static_cast<size_t>(AUDIOLIB_smoothedDelayNChannel_getHandleSize(&kerInitArgs)));
      if (!_handle) {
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
               kerSetArgs.delay         = _delay.data();
               kerSetArgs.smoothingTime = 0.0f;
               status                   = AUDIOLIB_smoothedDelayNChannel_set(_handle.get(), &kerSetArgs);
               if (errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayNChannel_set")) {
                  (void) applyParams(_delay.data(), _smoothingTime, "SmoothedDelayNChannel constructor", errorCtx);
               }
               cleanInternalBuffers();
            }
         }
      }
   }
}

template <typename T>
bool SmoothedDelayNChannel<T>::applyParams(const uint32_t *pDelay,
                                           float           smoothingTime,
                                           const char     *caller,
                                           ErrorCtxt      &errorCtx) noexcept
{
   if (!isValidSmoothingTime(smoothingTime)) {
      errorCtx.setInvalidParameterError(caller, "smoothingTime is out of range");
   }
   else {
      for (size_t ch = 0U; ch < _numChannels; ch++) {
         if (pDelay[ch] > _config.maxDelay) { // NOLINT(MISRA.PTR.ARITH)
            errorCtx.setInvalidParameterError(caller, "a delay exceeds maxDelay");
            break;
         }
      }
   }

   if (errorCtx.isSuccess()) {
      if (pDelay != _delay.data()) {
         (void) memcpy(_delay.data(), pDelay, _numChannels * sizeof(uint32_t));
      }
      _smoothingTime = smoothingTime;

      AUDIOLIB_smoothedDelayNChannel_SetArgs kerSetArgs = {};
      kerSetArgs.delay         = _delay.data();
      kerSetArgs.smoothingTime = _smoothingTime;
      AUDIOLIB_STATUS status   = AUDIOLIB_smoothedDelayNChannel_set(_handle.get(), &kerSetArgs);
      (void) errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayNChannel_set");
   }

   return errorCtx.isSuccess();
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
   const size_t delayBytes = _numChannels * sizeof(uint32_t);

   if (value == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayNChannel::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<SmoothedDelayNChannelParamId>(paramId)) {
      case SmoothedDelayNChannelParamId::kDelay: {
         if (size < delayBytes) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams",
                                              "Value size smaller than expected for kDelay");
         }
         else {
            (void) applyParams(static_cast<const uint32_t *>(value), _smoothingTime, "SmoothedDelayNChannel::setParams",
                               errorCtx);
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
            (void) applyParams(_delay.data(), smoothingTime, "SmoothedDelayNChannel::setParams", errorCtx);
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
         else if (pParams->pDelay == nullptr) {
            errorCtx.setNullPointerError("SmoothedDelayNChannel::setParams", "pointer pDelay is null");
         }
         else {
            (void) applyParams(pParams->pDelay, pParams->smoothingTime, "SmoothedDelayNChannel::setParams", errorCtx);
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel::setParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool SmoothedDelayNChannel<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   const size_t delayBytes = _numChannels * sizeof(uint32_t);

   if (size == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayNChannel::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<SmoothedDelayNChannelParamId>(paramId)) {
      case SmoothedDelayNChannelParamId::kDelay: {
         if ((value == nullptr) || (*size < delayBytes)) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::getParams", "Value size smaller than expected");
         }
         else {
            (void) memcpy(value, _delay.data(), delayBytes);
         }
         *size = delayBytes;
         break;
      }
      case SmoothedDelayNChannelParamId::kSmoothingTime: {
         if ((value == nullptr) || (*size < sizeof(float))) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::getParams", "Value size smaller than expected");
         }
         else {
            (void) memcpy(value, &_smoothingTime, sizeof(float));
         }
         *size = sizeof(float);
         break;
      }
      case SmoothedDelayNChannelParamId::kAll: {
         SmoothedDelayNChannelTunableParams<T> *pParams = static_cast<SmoothedDelayNChannelTunableParams<T> *>(value);
         if ((value == nullptr) || (*size < sizeof(SmoothedDelayNChannelTunableParams<T>))) {
            errorCtx.setInvalidParameterError("SmoothedDelayNChannel::getParams", "Value size smaller than expected");
         }
         else if (pParams->pDelay == nullptr) {
            errorCtx.setNullPointerError("SmoothedDelayNChannel::getParams", "pointer pDelay is null");
         }
         else {
            (void) memcpy(pParams->pDelay, _delay.data(), delayBytes);
            pParams->smoothingTime = _smoothingTime;
         }
         *size = sizeof(SmoothedDelayNChannelTunableParams<T>);
         break;
      }
      default:
         errorCtx.setInvalidParameterError("SmoothedDelayNChannel::getParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T> void SmoothedDelayNChannel<T>::exec() noexcept
{
   AUDIOLIB_smoothedDelayNChannel_exec(_handle.get(), _in.pBuf, _state.pBuf, _out.pBuf, _scratch);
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
