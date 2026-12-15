// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_smoothedDelayMixer.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

static_assert(kSmoothedDelayMixerMaxInChannels == static_cast<size_t>(AUDIOLIB_SMOOTHEDDELAYMIXER_MAX_NUM_IN_CHANNELS),
              "node input channel limit must match the kernel");
static_assert(kSmoothedDelayMixerMaxOutChannels ==
                  static_cast<size_t>(AUDIOLIB_SMOOTHEDDELAYMIXER_MAX_NUM_OUT_CHANNELS),
              "node output channel limit must match the kernel");
static_assert(kSmoothedDelayMixerMaxPaths == static_cast<size_t>(AUDIOLIB_SMOOTHEDDELAYMIXER_MAX_NUM_PATHS),
              "node path limit must match the kernel");

namespace {
// The kernel takes any finite value >= 0; the upper bound only rejects values that are clearly unit mistakes.
constexpr float kMaxSmoothingTimeMs = 10000.0f;

bool isValidSmoothingTime(float smoothingTime) noexcept
{
   return std::isfinite(smoothingTime) && (smoothingTime >= 0.0f) && (smoothingTime <= kMaxSmoothingTimeMs);
}
} // namespace

//! [TISP::SmoothedDelayMixer constructor]

template <typename T>
SmoothedDelayMixer<T>::SmoothedDelayMixer(const TISP_BufDescList                   *pInputs,
                                          const TISP_BufDescList                   *pOutputs,
                                          const TISP_BufDescList                   *pStates,
                                          void                                     *pScratch,
                                          size_t                                    scratchBytes,
                                          const SmoothedDelayMixerConfig           *pConfig,
                                          const SmoothedDelayMixerTunableParams<T> *pDefaultTunableParams,
                                          const char                               *nodeName,
                                          uint32_t                                  nodeId,
                                          ErrorCtxt                                &errorCtx)
    : _in{}, _out{}, _state{}, _scratch(pScratch), _config{}, _inChannels(0U), _outChannels(0U), _numPaths(0U),
      _smoothingTimeDelay(0.0f), _smoothingTimeGain(0.0f), _delay{}, _gain{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayMixer constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayMixer constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else if (pScratch == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayMixer constructor", "scratch pointer pScratch is null");
   }
   else if (pConfig->mode > 1U) {
      errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor", "mode must be either zero or one");
   }
   else if (pConfig->maxDelay > static_cast<uint32_t>(AUDIOLIB_SMOOTHEDDELAYMIXER_MAX_DELAY)) {
      errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor",
                                        "maxDelay must not exceed AUDIOLIB_SMOOTHEDDELAYMIXER_MAX_DELAY");
   }
   else if ((pConfig->samplingRate < 1) || (pConfig->samplingRate > 192000)) {
      errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor", "samplingRate is out of range");
   }
   else if (!isValidSmoothingTime(pDefaultTunableParams->smoothingTimeDelay)) {
      errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor", "smoothingTimeDelay is out of range");
   }
   else if (!isValidSmoothingTime(pDefaultTunableParams->smoothingTimeGain)) {
      errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor", "smoothingTimeGain is out of range");
   }
   else {
      _config             = *pConfig;
      _smoothingTimeDelay = pDefaultTunableParams->smoothingTimeDelay;
      _smoothingTimeGain  = pDefaultTunableParams->smoothingTimeGain;
   }

   // Buffer checks (skipped once an error is set): one input, one output, and one delay state
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "SmoothedDelayMixer constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "SmoothedDelayMixer constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, 1U, 1U, "SmoothedDelayMixer constructor (states)", errorCtx)) {
      _in    = pInputs->pDesc[0];
      _out   = pOutputs->pDesc[0];
      _state = pStates->pDesc[0];

      // Channels are columns when interleaved, rows otherwise; samples are the other dimension
      const bool   isInterleaved = (_in.isInterleave == 1U);
      const size_t inSamples     = isInterleaved ? _in.height : _in.width;
      const size_t outSamples    = isInterleaved ? _out.height : _out.width;
      _inChannels                = isInterleaved ? _in.width : _in.height;
      _outChannels               = isInterleaved ? _out.width : _out.height;
      _numPaths                  = _inChannels * _outChannels;

      // In and out are separate objects, so relational pointer compares are undefined; compare addresses instead
      const uintptr_t inBegin  = reinterpret_cast<uintptr_t>(_in.pBuf);  // NOLINT(MISRA.CAST.PTR_TO_INT)
      const uintptr_t outBegin = reinterpret_cast<uintptr_t>(_out.pBuf); // NOLINT(MISRA.CAST.PTR_TO_INT)
      const uintptr_t inEnd    = inBegin + (_in.pitchBytes * _in.height);
      const uintptr_t outEnd   = outBegin + (_out.pitchBytes * _out.height);

      if (_in.isInterleave != _out.isInterleave) {
         errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor", "input and output interleave must match");
      }
      else if (inSamples != outSamples) {
         errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor",
                                           "output number of samples must match the input");
      }
      else if ((_inChannels == 0U) || (_inChannels > kSmoothedDelayMixerMaxInChannels)) {
         errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor",
                                           "number of input channels must be 1 to kSmoothedDelayMixerMaxInChannels");
      }
      else if ((_outChannels == 0U) || (_outChannels > kSmoothedDelayMixerMaxOutChannels)) {
         errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor",
                                           "number of output channels must be 1 to kSmoothedDelayMixerMaxOutChannels");
      }
      else if (_state.height < _inChannels) {
         errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor",
                                           "delay state must have one row per input channel");
      }
      else if (_in.pBuf == _out.pBuf) {
         errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor", "in-place operation is not supported");
      }
      else if ((inBegin < outEnd) && (outBegin < inEnd)) {
         errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor",
                                           "input and output buffers must not overlap");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess() && (pDefaultTunableParams->pDelay != nullptr) &&
       validateDelays(pDefaultTunableParams->pDelay, "SmoothedDelayMixer constructor", errorCtx)) {
      (void) memcpy(_delay.data(), pDefaultTunableParams->pDelay, _numPaths * sizeof(uint32_t));
   }

   if (errorCtx.isSuccess() && (pDefaultTunableParams->pGain != nullptr) &&
       validateGains(pDefaultTunableParams->pGain, "SmoothedDelayMixer constructor", errorCtx)) {
      (void) memcpy(_gain.data(), pDefaultTunableParams->pGain, _numPaths * sizeof(float));
   }

   if (errorCtx.isSuccess()) {
      if (pDefaultTunableParams->pGain == nullptr) {
         // The kernel starts every path at gain 0 (silent); the node's default is unity on every path
         for (size_t p = 0U; p < _numPaths; p++) {
            _gain[p] = 1.0f;
         }
      }

      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,height=%zu,outWidth=%zu,outHeight=%zu,widthD=%zu,heightD=%zu,maxDelay=%u,mode=%u,"
                      "isInterleave=%u",
                      _in.width, _in.height, _out.width, _out.height, _state.width, _state.height, _config.maxDelay,
                      _config.mode, static_cast<uint32_t>(_in.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /*************************************************************************************/
      /* Initialize data structures required by AUDIOLIB_smoothedDelayMixer from AUDIOLIB  */
      /*************************************************************************************/
      AUDIOLIB_smoothedDelayMixer_InitArgs kerInitArgs = {};
      kerInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.interleave   = _in.isInterleave;
      kerInitArgs.mode         = _config.mode;
      kerInitArgs.samplingRate = _config.samplingRate;
      kerInitArgs.maxDelay     = _config.maxDelay;

      _handle = make_unique_handle<char>(static_cast<size_t>(AUDIOLIB_smoothedDelayMixer_getHandleSize(&kerInitArgs)));
      if (!_handle) {
         errorCtx.setMemoryError("SmoothedDelayMixer constructor", "failed to allocate smoothedDelayMixer handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn    = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsDelay = TISP_toAudiolibBufParams2D<T>(_state);
         AUDIOLIB_bufParams2D_t bufParamsOut   = TISP_toAudiolibBufParams2D<T>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/
         AUDIOLIB_STATUS status = AUDIOLIB_smoothedDelayMixer_init_checkParams(_handle.get(), &bufParamsIn,
                                                                               &bufParamsDelay, &bufParamsOut,
                                                                               &kerInitArgs);

         /******************************************************************************/
         /* Call init function from AUDIOLIB for smoothedDelayMixer to set SE/SA params */
         /******************************************************************************/
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayMixer_init_checkParams")) {
            status = AUDIOLIB_smoothedDelayMixer_init(_handle.get(), &bufParamsIn, &bufParamsDelay, &bufParamsOut,
                                                      &kerInitArgs);
         }
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayMixer_init")) {
            const int32_t needBytes = AUDIOLIB_smoothedDelayMixer_getScratchSize(_handle.get());
            if ((needBytes < 0) || (scratchBytes < static_cast<size_t>(needBytes))) {
               errorCtx.setInvalidParameterError("SmoothedDelayMixer constructor",
                                                 "scratchBytes is smaller than the kernel scratch size");
            }
            else {
               // Smoothing times 0 snap the kernel to the defaults, so the node does not fade in from delay 0, gain 0
               AUDIOLIB_smoothedDelayMixer_SetArgs kerSetArgs = {};
               kerSetArgs.delay              = _delay.data();
               kerSetArgs.gain               = _gain.data();
               kerSetArgs.smoothingTimeDelay = 0.0f;
               kerSetArgs.smoothingTimeGain  = 0.0f;
               status                        = AUDIOLIB_smoothedDelayMixer_set(_handle.get(), &kerSetArgs);
               if (errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayMixer_set")) {
                  SmoothedDelayMixerTunableParams<T> params;
                  params.pDelay             = _delay.data();
                  params.pGain              = _gain.data();
                  params.smoothingTimeDelay = _smoothingTimeDelay;
                  params.smoothingTimeGain  = _smoothingTimeGain;
                  applyTunableParams(params, errorCtx);
               }
               cleanInternalBuffers();
            }
         }
      }
   }
}

template <typename T>
bool SmoothedDelayMixer<T>::validateDelays(const void *pDelay, const char *funcName, ErrorCtxt &errorCtx) noexcept
{
   // memcpy reads each value: the caller's array may be unaligned
   const uint8_t *pBytes = static_cast<const uint8_t *>(pDelay);

   // The error state ends the loop at the first bad delay, so it needs no break (MISRA 6-5-6)
   for (size_t p = 0U; (p < _numPaths) && errorCtx.isSuccess(); p++) {
      uint32_t delay = 0U;
      (void) memcpy(&delay, &pBytes[p * sizeof(uint32_t)], sizeof(delay)); // NOLINT(MISRA.PTR.ARITH)
      if (delay > _config.maxDelay) {
         errorCtx.setInvalidParameterError(funcName, "a delay exceeds maxDelay");
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool SmoothedDelayMixer<T>::validateGains(const void *pGain, const char *funcName, ErrorCtxt &errorCtx) noexcept
{
   // memcpy reads each value: the caller's array may be unaligned
   const uint8_t *pBytes = static_cast<const uint8_t *>(pGain);

   // The error state ends the loop at the first bad gain, so it needs no break (MISRA 6-5-6)
   for (size_t p = 0U; (p < _numPaths) && errorCtx.isSuccess(); p++) {
      float gain = 0.0f;
      (void) memcpy(&gain, &pBytes[p * sizeof(float)], sizeof(gain)); // NOLINT(MISRA.PTR.ARITH)
      if (!std::isfinite(gain)) {
         errorCtx.setInvalidParameterError(funcName, "a gain is not finite");
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
void SmoothedDelayMixer<T>::applyTunableParams(const SmoothedDelayMixerTunableParams<T> &params,
                                               ErrorCtxt                                &errorCtx) noexcept
{
   // The kernel copies the arrays during set() and keeps no use of these pointers in exec()
   AUDIOLIB_smoothedDelayMixer_SetArgs kerSetArgs = {};
   kerSetArgs.delay                               = params.pDelay;
   kerSetArgs.gain                                = params.pGain;
   kerSetArgs.smoothingTimeDelay                  = params.smoothingTimeDelay;
   kerSetArgs.smoothingTimeGain                   = params.smoothingTimeGain;
   AUDIOLIB_STATUS status                         = AUDIOLIB_smoothedDelayMixer_set(_handle.get(), &kerSetArgs);
   (void) errorCtx.remapXLIBError(status, "AUDIOLIB_smoothedDelayMixer_set");

   // Only an accepted update reaches the node's arrays: a rejected one leaves them unchanged
   if (errorCtx.isSuccess()) {
      if (params.pDelay != _delay.data()) {
         (void) memcpy(_delay.data(), params.pDelay, _numPaths * sizeof(uint32_t));
      }
      if (params.pGain != _gain.data()) {
         (void) memcpy(_gain.data(), params.pGain, _numPaths * sizeof(float));
      }
      _smoothingTimeDelay = params.smoothingTimeDelay;
      _smoothingTimeGain  = params.smoothingTimeGain;
   }
}

template <typename T> void *SmoothedDelayMixer<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _in.pBuf : nullptr;
}

template <typename T> void *SmoothedDelayMixer<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _out.pBuf : nullptr;
}

template <typename T> size_t SmoothedDelayMixer<T>::getNumInputs() const noexcept { return 1U; }

template <typename T> size_t SmoothedDelayMixer<T>::getNumOutputs() const noexcept { return 1U; }

template <typename T> void SmoothedDelayMixer<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T>
bool SmoothedDelayMixer<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   SmoothedDelayMixerTunableParams<T> params;
   params.pDelay             = _delay.data();
   params.pGain              = _gain.data();
   params.smoothingTimeDelay = _smoothingTimeDelay;
   params.smoothingTimeGain  = _smoothingTimeGain;

   if (value == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayMixer::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<SmoothedDelayMixerParamId>(paramId)) {
      case SmoothedDelayMixerParamId::kDelay: {
         if (size < (_numPaths * sizeof(uint32_t))) {
            errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams",
                                              "Value size smaller than expected for kDelay");
         }
         else if (validateDelays(value, "SmoothedDelayMixer::setParams", errorCtx)) {
            params.pDelay = static_cast<uint32_t *>(value);
         }
         else {
            /* Error already reported by validateDelays */
         }
         break;
      }
      case SmoothedDelayMixerParamId::kGain: {
         if (size < (_numPaths * sizeof(float))) {
            errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams",
                                              "Value size smaller than expected for kGain");
         }
         else if (validateGains(value, "SmoothedDelayMixer::setParams", errorCtx)) {
            params.pGain = static_cast<float *>(value);
         }
         else {
            /* Error already reported by validateGains */
         }
         break;
      }
      case SmoothedDelayMixerParamId::kSmoothingTimeDelay: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams",
                                              "Value size smaller than expected for kSmoothingTimeDelay");
         }
         else {
            float smoothingTimeDelay = 0.0f;
            (void) memcpy(&smoothingTimeDelay, value, sizeof(float));
            if (!isValidSmoothingTime(smoothingTimeDelay)) {
               errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams",
                                                 "smoothingTimeDelay is out of range");
            }
            else {
               params.smoothingTimeDelay = smoothingTimeDelay;
            }
         }
         break;
      }
      case SmoothedDelayMixerParamId::kSmoothingTimeGain: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams",
                                              "Value size smaller than expected for kSmoothingTimeGain");
         }
         else {
            float smoothingTimeGain = 0.0f;
            (void) memcpy(&smoothingTimeGain, value, sizeof(float));
            if (!isValidSmoothingTime(smoothingTimeGain)) {
               errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams", "smoothingTimeGain is out of range");
            }
            else {
               params.smoothingTimeGain = smoothingTimeGain;
            }
         }
         break;
      }
      case SmoothedDelayMixerParamId::kAll: {
         const SmoothedDelayMixerTunableParams<T> *pParams =
             static_cast<const SmoothedDelayMixerTunableParams<T> *>(value);
         if (size < sizeof(SmoothedDelayMixerTunableParams<T>)) {
            errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else if (pParams->pDelay == nullptr) {
            errorCtx.setNullPointerError("SmoothedDelayMixer::setParams", "delay pointer pDelay is null");
         }
         else if (pParams->pGain == nullptr) {
            errorCtx.setNullPointerError("SmoothedDelayMixer::setParams", "gain pointer pGain is null");
         }
         else if (!isValidSmoothingTime(pParams->smoothingTimeDelay)) {
            errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams", "smoothingTimeDelay is out of range");
         }
         else if (!isValidSmoothingTime(pParams->smoothingTimeGain)) {
            errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams", "smoothingTimeGain is out of range");
         }
         else if (!validateDelays(pParams->pDelay, "SmoothedDelayMixer::setParams", errorCtx)) {
            /* Error already reported by validateDelays */
         }
         else if (validateGains(pParams->pGain, "SmoothedDelayMixer::setParams", errorCtx)) {
            params = *pParams;
         }
         else {
            /* Error already reported by validateGains */
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("SmoothedDelayMixer::setParams", "Invalid paramId");
         break;
      }
   }

   // The kernel holds the delay cross-fade and the gain ramps: hand it the new values for the next exec()
   if (errorCtx.isSuccess()) {
      applyTunableParams(params, errorCtx);
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool SmoothedDelayMixer<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   const size_t delayBytes   = _numPaths * sizeof(uint32_t);
   const size_t gainBytes    = _numPaths * sizeof(float);
   size_t       expectedSize = 0U;
   const void  *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("SmoothedDelayMixer::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<SmoothedDelayMixerParamId>(paramId)) {
      case SmoothedDelayMixerParamId::kDelay:
         expectedSize = delayBytes;
         pSrc         = _delay.data();
         break;
      case SmoothedDelayMixerParamId::kGain:
         expectedSize = gainBytes;
         pSrc         = _gain.data();
         break;
      case SmoothedDelayMixerParamId::kSmoothingTimeDelay:
         expectedSize = sizeof(_smoothingTimeDelay);
         pSrc         = &_smoothingTimeDelay;
         break;
      case SmoothedDelayMixerParamId::kSmoothingTimeGain:
         expectedSize = sizeof(_smoothingTimeGain);
         pSrc         = &_smoothingTimeGain;
         break;
      case SmoothedDelayMixerParamId::kAll:
         expectedSize = sizeof(SmoothedDelayMixerTunableParams<T>);
         break;
      default:
         errorCtx.setInvalidParameterError("SmoothedDelayMixer::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("SmoothedDelayMixer::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("SmoothedDelayMixer::getParams", "Value size smaller than expected");
      }
      else if (static_cast<SmoothedDelayMixerParamId>(paramId) == SmoothedDelayMixerParamId::kAll) {
         SmoothedDelayMixerTunableParams<T> *pParams = static_cast<SmoothedDelayMixerTunableParams<T> *>(value);
         if (pParams->pDelay == nullptr) {
            errorCtx.setNullPointerError("SmoothedDelayMixer::getParams", "delay pointer pDelay is null");
         }
         else if (pParams->pGain == nullptr) {
            errorCtx.setNullPointerError("SmoothedDelayMixer::getParams", "gain pointer pGain is null");
         }
         else {
            (void) memcpy(pParams->pDelay, _delay.data(), delayBytes);
            (void) memcpy(pParams->pGain, _gain.data(), gainBytes);
            pParams->smoothingTimeDelay = _smoothingTimeDelay;
            pParams->smoothingTimeGain  = _smoothingTimeGain;
         }
      }
      else {
         (void) memcpy(value, pSrc, expectedSize);
      }
      *size = expectedSize;
   }

   return errorCtx.isSuccess();
}

template <typename T> void SmoothedDelayMixer<T>::exec() noexcept
{
   AUDIOLIB_smoothedDelayMixer_exec(_handle.get(), _in.pBuf, _state.pBuf, _out.pBuf, _scratch);
}

template <typename T> void SmoothedDelayMixer<T>::cleanInternalBuffers() noexcept
{
   // Linear rows shift through the whole stride and circular rings wrap over it, so every row is live to its pitch
   if ((_state.pBuf != nullptr) && (_state.height > 0U)) {
      (void) memset(_state.pBuf, 0, _state.height * _state.pitchBytes);
   }
}

template class SmoothedDelayMixer<float>;
template class SmoothedDelayMixer<double>;

} // namespace AUDIOLIB
} // namespace TISP
