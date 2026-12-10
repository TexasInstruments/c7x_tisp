// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_noiseGate.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

template <typename T>
NoiseGate<T>::NoiseGate(const TISP_BufDescList          *pInputs,
                        const TISP_BufDescList          *pOutputs,
                        const TISP_BufDescList          *pStates,
                        void                            *pScratch,
                        size_t                           scratchBytes,
                        const NoiseGateConfig           *pConfig,
                        const NoiseGateTunableParams<T> *pDefaultTunableParams,
                        const char                      *nodeName,
                        uint32_t                         nodeId,
                        ErrorCtxt                       &errorCtx)
    : _in{}, _out{}, _state{}, _config{}, _tunableParams{}, _numChannels{0}, _blockSize{0}, _rmsCoeff{0.0f},
      _lowerThreshold{0.0f}, _upperThreshold{0.0f}, _holdBlocks{0}, _loudestLevel{0.0f}, _level{0.0f}, _isOpen{0},
      _holdCount{0}, _levelSetArgs{}, _gainSetArgs{}, _pHandleStats{nullptr}, _pHandleLevel{nullptr},
      _pHandleDelay{nullptr}, _pHandleGain{nullptr}, _pRmsLevel{nullptr}, _pDelayed{nullptr}, _pChannelLevel{nullptr},
      _pDelayScratch{nullptr}, _execImpl{nullptr}, _linkImpl{nullptr},
      _gainChangeImpl{&NoiseGate::keepGain, &NoiseGate::startGain}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("NoiseGate constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("NoiseGate constructor", "default params pointer pDefaultTunableParams is null");
   }
   else if (pScratch == nullptr) {
      errorCtx.setNullPointerError("NoiseGate constructor", "scratch pointer pScratch is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   // only kRms keeps a level across frames, so only kRms requires state 1
   const bool   isRms        = (_config.levelDetector == static_cast<uint32_t>(NoiseGateLevelDetector::kRms));
   const size_t minNumStates = isRms ? 2U : 1U;
   if (errorCtx.isSuccess() && TISP_checkBufDescList<T>(pInputs, 1U, 1U, "NoiseGate constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "NoiseGate constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, minNumStates, 2U, "NoiseGate constructor (states)", errorCtx)) {
      _in          = pInputs->pDesc[0];
      _out         = pOutputs->pDesc[0];
      _state       = pStates->pDesc[0];
      _numChannels = _in.height;
      _blockSize   = _in.width;

      if ((_in.isInterleave != 0U) || (_out.isInterleave != 0U)) {
         errorCtx.setInvalidParameterError("NoiseGate constructor", "input and output must be planar");
      }
      else if ((_numChannels < 1U) || (_blockSize < 1U)) {
         errorCtx.setInvalidParameterError("NoiseGate constructor", "input must hold at least one sample");
      }
      else if (_numChannels > MAX_NUM_CHANNELS) {
         errorCtx.setInvalidParameterError("NoiseGate constructor", "number of channels must not exceed 64");
      }
      else if ((_out.width != _blockSize) || (_out.height != _numChannels)) {
         errorCtx.setInvalidParameterError("NoiseGate constructor", "output must have the input's width and height");
      }
      else if ((_config.samplingRate < 1) || (_config.samplingRate > 192000)) {
         errorCtx.setInvalidParameterError("NoiseGate constructor", "samplingRate is out of range");
      }
      else if (_config.levelDetector > static_cast<uint32_t>(NoiseGateLevelDetector::kRms)) {
         errorCtx.setInvalidParameterError("NoiseGate constructor", "levelDetector must be 0, 1 or 2");
      }
      else if (!((_config.rmsTime >= 1e-05f) && (_config.rmsTime <= 10.0f))) {
         errorCtx.setInvalidParameterError("NoiseGate constructor", "rmsTime is out of range");
      }
      else if ((_config.lookaheadSamples < 1U) ||
               (_config.lookaheadSamples > static_cast<uint32_t>(_config.samplingRate))) {
         errorCtx.setInvalidParameterError("NoiseGate constructor", "lookaheadSamples is out of range");
      }
      else if ((_state.height < _numChannels) || (_state.width < (_config.lookaheadSamples + _blockSize))) {
         errorCtx.setInvalidParameterError("NoiseGate constructor",
                                           "delay line must have one row of lookaheadSamples + blockSize per channel");
      }
      else if (isRms && ((pStates->pDesc[1].height < 1U) || (pStates->pDesc[1].width < _numChannels))) {
         errorCtx.setInvalidParameterError("NoiseGate constructor", "level state must have one element per channel");
      }
      else if (scratchBytes < calcScratchSize(_numChannels, _blockSize)) {
         errorCtx.setInvalidParameterError("NoiseGate constructor",
                                           "scratchBytes is smaller than calcScratchSize(channels, samples)");
      }
      else {
         (void) checkTunableParams(_tunableParams, "NoiseGate constructor", errorCtx);
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,height=%zu,isInterleave=%u,levelDetector=%u,lookaheadSamples=%u", _in.width,
                      _in.height, static_cast<uint32_t>(_in.isInterleave), _config.levelDetector,
                      _config.lookaheadSamples);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      // one sub-block per frame and channel; kPeak takes one peak over all channels
      AUDIOLIB_subBlockStatistics_InitArgs statsInitArgs;
      statsInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
      statsInitArgs.subBlockSize = static_cast<uint32_t>(_blockSize);
      statsInitArgs.streamMode   = AUDIOLIB_SUBBLOCKSTATISTICS_STREAM_OFF;

      AUDIOLIB_envelopeDetector_InitArgs levelInitArgs;
      levelInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
      levelInitArgs.samplingRate = _config.samplingRate;

      AUDIOLIB_delayNChannel_InitArgs delayInitArgs;
      delayInitArgs.funcStyle  = AUDIOLIB_FUNCTION_OPTIMIZED;
      delayInitArgs.interleave = 0U;
      delayInitArgs.mode       = 0U;
      for (size_t ch = 0; ch < _numChannels; ch++) {
         delayInitArgs.delaySize[ch] = _config.lookaheadSamples;
      }

      AUDIOLIB_gainSmoothing_InitArgs gainInitArgs;
      gainInitArgs.funcStyle     = AUDIOLIB_FUNCTION_OPTIMIZED;
      gainInitArgs.samplingRate  = static_cast<float>(_config.samplingRate);
      gainInitArgs.isInterleaved = 0U;

      _handleStats = make_unique_handle<char>(AUDIOLIB_subBlockStatistics_getHandleSize(&statsInitArgs));
      _handleLevel = make_unique_handle<char>(AUDIOLIB_envelopeDetector_getHandleSize(&levelInitArgs));
      _handleDelay = make_unique_handle<char>(AUDIOLIB_delayNChannel_getHandleSize(&delayInitArgs));
      _handleGain  = make_unique_handle<char>(AUDIOLIB_gainSmoothing_getHandleSize(&gainInitArgs));

      if (!_handleStats || !_handleLevel || !_handleDelay || !_handleGain) {
         errorCtx.setMemoryError("NoiseGate constructor", "failed to allocate noiseGate handles");
      }
      else {
         _pHandleStats  = _handleStats.get();
         _pHandleLevel  = _handleLevel.get();
         _pHandleDelay  = _handleDelay.get();
         _pHandleGain   = _handleGain.get();
         if (isRms) {
            _pRmsLevel = static_cast<T *>(pStates->pDesc[1].pBuf);
         }
         _pDelayed      = static_cast<T *>(pScratch);
         _pChannelLevel = &_pDelayed[alignElements(_numChannels * _blockSize)]; // NOLINT(MISRA.PTR.ARITH)
         _pDelayScratch = &_pChannelLevel[alignElements(_numChannels)];        // NOLINT(MISRA.PTR.ARITH)

         AUDIOLIB_bufParams2D_t bufParamsIn    = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsOut   = TISP_toAudiolibBufParams2D<T>(_out);
         AUDIOLIB_bufParams2D_t bufParamsState = TISP_toAudiolibBufParams2D<T>(_state);
         AUDIOLIB_bufParams2D_t bufParamsDelayed;
         bufParamsDelayed.data_type = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);
         bufParamsDelayed.dim_x     = static_cast<uint32_t>(_blockSize);
         bufParamsDelayed.dim_y     = static_cast<uint32_t>(_numChannels);
         bufParamsDelayed.stride_y  = static_cast<int32_t>(_blockSize * sizeof(T));
         AUDIOLIB_bufParams2D_t bufParamsChannel;
         bufParamsChannel.data_type = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);
         bufParamsChannel.dim_x     = 1U;
         bufParamsChannel.dim_y     = static_cast<uint32_t>(_numChannels);
         bufParamsChannel.stride_y  = static_cast<int32_t>(sizeof(T));
         AUDIOLIB_bufParams2D_t bufParamsLevel;
         bufParamsLevel.data_type = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);
         bufParamsLevel.dim_x     = 1U;
         bufParamsLevel.dim_y     = 1U;
         bufParamsLevel.stride_y  = static_cast<int32_t>(sizeof(T));

         AUDIOLIB_STATUS status = AUDIOLIB_subBlockStatistics_init_checkParams(_pHandleStats, &bufParamsIn,
                                                                               &bufParamsChannel, &statsInitArgs);
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_subBlockStatistics_init_checkParams")) {
            status = AUDIOLIB_subBlockStatistics_init(_pHandleStats, &bufParamsIn, &bufParamsChannel, &statsInitArgs);
         }
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_subBlockStatistics_init")) {
            const bool isPeak = (_config.levelDetector == static_cast<uint32_t>(NoiseGateLevelDetector::kPeak));
            AUDIOLIB_subBlockStatistics_SetArgs statsSetArgs;
            statsSetArgs.flagPerChanStats = isPeak ? 0U : 1U;
            statsSetArgs.statisticsType   = isPeak ? AUDIOLIB_STAT_MAX_ABS : AUDIOLIB_STAT_AVG_ENERGY;
            statsSetArgs.funcStyle        = AUDIOLIB_FUNCTION_OPTIMIZED;
            status                        = AUDIOLIB_subBlockStatistics_set(_pHandleStats, &statsSetArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_subBlockStatistics_set");
         }

         if (errorCtx.isSuccess()) {
            status = AUDIOLIB_envelopeDetector_init_checkParams(_pHandleLevel, &bufParamsLevel, &bufParamsLevel,
                                                                &levelInitArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_envelopeDetector_init_checkParams")) {
               status = AUDIOLIB_envelopeDetector_init(_pHandleLevel, &bufParamsLevel, &bufParamsLevel, &levelInitArgs);
               errorCtx.remapXLIBError(status, "AUDIOLIB_envelopeDetector_init");
            }
         }

         if (errorCtx.isSuccess()) {
            status = AUDIOLIB_delayNChannel_init_checkParams(_pHandleDelay, &bufParamsIn, &bufParamsState,
                                                             &bufParamsDelayed, &delayInitArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_delayNChannel_init_checkParams")) {
               status = AUDIOLIB_delayNChannel_init(_pHandleDelay, &bufParamsIn, &bufParamsState, &bufParamsDelayed,
                                                    &delayInitArgs);
               errorCtx.remapXLIBError(status, "AUDIOLIB_delayNChannel_init");
            }
         }

         if (errorCtx.isSuccess()) {
            status =
                AUDIOLIB_gainSmoothing_init_checkParams(_pHandleGain, &bufParamsDelayed, &bufParamsOut, &gainInitArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_gainSmoothing_init_checkParams")) {
               status = AUDIOLIB_gainSmoothing_init(_pHandleGain, &bufParamsDelayed, &bufParamsOut, &gainInitArgs);
               errorCtx.remapXLIBError(status, "AUDIOLIB_gainSmoothing_init");
            }
         }

         if (errorCtx.isSuccess()) {
            // kRms steps once per frame: 1 - exp(-B / (fs * rmsTime))
            if (isRms) {
               const float rmsArg =
                   -static_cast<float>(_blockSize) / (static_cast<float>(_config.samplingRate) * _config.rmsTime);
               _rmsCoeff = 1.0f - static_cast<float>(std::exp(static_cast<double>(rmsArg)));
            }
            if (_config.levelDetector == static_cast<uint32_t>(NoiseGateLevelDetector::kPeak)) {
               _linkImpl = &NoiseGate::linkPeakLevel;
            }
            else if (isRms) {
               _linkImpl = &NoiseGate::linkRmsLevels;
            }
            else {
               _linkImpl = &NoiseGate::linkEnergyLevels;
            }

            setCoeffs(errorCtx);
         }
         if (errorCtx.isSuccess()) {
            resetState(errorCtx);
            selectExec();
         }
      }
   }
}

template <typename T>
bool NoiseGate<T>::checkTunableParams(const NoiseGateTunableParams<T> &params,
                                      const char                      *funcName,
                                      ErrorCtxt                       &errorCtx) noexcept
{
   if (params.bypassMode > 1U) {
      errorCtx.setInvalidParameterError(funcName, "bypass mode must be either zero or one");
   }
   else if (!((params.thresholdDb >= -100.0f) && (params.thresholdDb <= 20.0f))) {
      errorCtx.setInvalidParameterError(funcName, "thresholdDb is out of range");
   }
   else if (!((params.deltaDb >= 0.0f) && (params.deltaDb <= 20.0f))) {
      errorCtx.setInvalidParameterError(funcName, "deltaDb is out of range");
   }
   else if (!((params.holdTime >= 0.0f) && (params.holdTime <= 10.0f))) {
      errorCtx.setInvalidParameterError(funcName, "holdTime is out of range");
   }
   else if (!((params.attackTime >= 1e-05f) && (params.attackTime <= 10.0f))) {
      errorCtx.setInvalidParameterError(funcName, "attackTime is out of range");
   }
   else if (!((params.releaseTime >= 1e-05f) && (params.releaseTime <= 10.0f))) {
      errorCtx.setInvalidParameterError(funcName, "releaseTime is out of range");
   }
   else if (!((params.openTime >= 1e-05f) && (params.openTime <= 10.0f))) {
      errorCtx.setInvalidParameterError(funcName, "openTime is out of range");
   }
   else if (!((params.closeTime >= 1e-05f) && (params.closeTime <= 10.0f))) {
      errorCtx.setInvalidParameterError(funcName, "closeTime is out of range");
   }
   else if (!((params.floorGain >= 0.0f) && (params.floorGain <= 1.0f))) {
      errorCtx.setInvalidParameterError(funcName, "floorGain is out of range");
   }
   else {
      /* Nothing to do here */
   }

   return errorCtx.isSuccess();
}

template <typename T> size_t NoiseGate<T>::alignElements(size_t numElements) noexcept
{
   constexpr size_t alignElems = TISP_SE_SA_ALIGN_BYTES / sizeof(T);

   return ((numElements + alignElems - 1U) / alignElems) * alignElems;
}

template <typename T> size_t NoiseGate<T>::calcScratchSize(size_t numChannels, size_t blockSize) noexcept
{
   const size_t frameElems = numChannels * blockSize;

   return (alignElements(frameElems) + alignElements(numChannels) + frameElems) * sizeof(T);
}

template <typename T> void NoiseGate<T>::setCoeffs(ErrorCtxt &errorCtx) noexcept
{
   // kPeak compares the squared peak, so its thresholds carry the factor 2 of the level p^2 / 2
   const float samplingRate = static_cast<float>(_config.samplingRate);
   const float blockSize    = static_cast<float>(_blockSize);
   const float scale   = (_config.levelDetector == static_cast<uint32_t>(NoiseGateLevelDetector::kPeak)) ? 2.0f : 1.0f;
   const float lowerDb = (_tunableParams.thresholdDb - _tunableParams.deltaDb) / 10.0f;
   const float upperDb = (_tunableParams.thresholdDb + _tunableParams.deltaDb) / 10.0f;
   _lowerThreshold     = scale * static_cast<float>(std::pow(10.0, static_cast<double>(lowerDb)));
   _upperThreshold     = scale * static_cast<float>(std::pow(10.0, static_cast<double>(upperDb)));
   _holdBlocks         = static_cast<int32_t>(((_tunableParams.holdTime * samplingRate) / blockSize) + 0.5f);
   // a hold already counting down is cut to the new hold time, so a shorter hold takes effect at once
   _holdCount = (_holdCount < _holdBlocks) ? _holdCount : _holdBlocks;

   // time / B turns the per-sample coefficient of AUDIOLIB_envelopeDetector into the per-frame one
   _levelSetArgs.attackTime  = _tunableParams.attackTime / blockSize;
   _levelSetArgs.releaseTime = _tunableParams.releaseTime / blockSize;
   errorCtx.remapXLIBError(AUDIOLIB_envelopeDetector_set(_pHandleLevel, &_levelSetArgs),
                           "AUDIOLIB_envelopeDetector_set");
}

template <typename T> void NoiseGate<T>::selectExec() noexcept
{
   _execImpl = (_tunableParams.bypassMode != 0U) ? &NoiseGate::execBypass : &NoiseGate::execGate;
}

template <typename T> void NoiseGate<T>::resetState(ErrorCtxt &errorCtx) noexcept
{
   for (size_t row = 0; row < _numChannels; row++) {
      uint8_t *pRow = static_cast<uint8_t *>(_state.pBuf) + (row * _state.pitchBytes); // NOLINT(MISRA.PTR.ARITH)
      (void) memset(pRow, 0, _state.width * sizeof(T));
   }
   if (_pRmsLevel != nullptr) {
      (void) memset(_pRmsLevel, 0, _numChannels * sizeof(T));
   }
   _isOpen    = 0;
   _holdCount = _holdBlocks;

   // init clears the level of AUDIOLIB_envelopeDetector, set restores its coefficients
   AUDIOLIB_envelopeDetector_InitArgs levelInitArgs;
   levelInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
   levelInitArgs.samplingRate = _config.samplingRate;
   AUDIOLIB_bufParams2D_t bufParamsLevel;
   bufParamsLevel.data_type = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);
   bufParamsLevel.dim_x     = 1U;
   bufParamsLevel.dim_y     = 1U;
   bufParamsLevel.stride_y  = static_cast<int32_t>(sizeof(T));
   if (errorCtx.remapXLIBError(AUDIOLIB_envelopeDetector_init(_pHandleLevel, &bufParamsLevel, &bufParamsLevel,
                                                              &levelInitArgs),
                               "AUDIOLIB_envelopeDetector_init")) {
      errorCtx.remapXLIBError(AUDIOLIB_envelopeDetector_set(_pHandleLevel, &_levelSetArgs),
                              "AUDIOLIB_envelopeDetector_set");
   }

   // fade time 0 sets the gain to the floor at once, then the closed gate's fade starts
   AUDIOLIB_gainSmoothing_SetArgs gainSetArgs;
   gainSetArgs.targetGain = _tunableParams.floorGain;
   gainSetArgs.fadeTime   = 0.0f;
   gainSetArgs.fadeType   = AUDIOLIB_GAINSMOOTHING_FADE_TYPE_SMOOTH;
   if (errorCtx.isSuccess() &&
       errorCtx.remapXLIBError(AUDIOLIB_gainSmoothing_set(_pHandleGain, &gainSetArgs), "AUDIOLIB_gainSmoothing_set")) {
      errorCtx.remapXLIBError(startGain(), "AUDIOLIB_gainSmoothing_set");
   }
}

template <typename T> void NoiseGate<T>::cleanInternalBuffers() noexcept
{
   // VirtualOp gives this function no error context; the constructor ran the same kernel calls with an error context
   ErrorCtxt errorCtx;
   resetState(errorCtx);
}

template <typename T> AUDIOLIB_STATUS NoiseGate<T>::keepGain() noexcept { return AUDIOLIB_SUCCESS; }

template <typename T> AUDIOLIB_STATUS NoiseGate<T>::startGain() noexcept
{
   // closed: to floorGain over closeTime, open: to 1 over openTime
   const float isOpen      = static_cast<float>(_isOpen);
   _gainSetArgs.targetGain = ((1.0f - isOpen) * _tunableParams.floorGain) + isOpen;
   _gainSetArgs.fadeTime =
       1000.0f * (((1.0f - isOpen) * _tunableParams.closeTime) + (isOpen * _tunableParams.openTime));
   _gainSetArgs.fadeType = AUDIOLIB_GAINSMOOTHING_FADE_TYPE_SMOOTH;
   return AUDIOLIB_gainSmoothing_set(_pHandleGain, &_gainSetArgs);
}

template <typename T> void NoiseGate<T>::linkEnergyLevels() noexcept
{
   const T *restrict pLevel = _pChannelLevel;
   const size_t numChannels = _numChannels;
   int32_t      maxBits     = 0;

   // energies are non-negative, so their maximum is taken on the bits as signed integers
#pragma MUST_ITERATE(1, 64, )
   for (size_t ch = 0; ch < numChannels; ch++) {
      maxBits = __max(maxBits, c7x::reinterpret<int32_t>(pLevel[ch])); // NOLINT(MISRA.PTR.ARITH)
   }
   _loudestLevel = c7x::reinterpret<float>(maxBits);
}

template <typename T> void NoiseGate<T>::linkRmsLevels() noexcept
{
   const T *restrict pLevel = _pChannelLevel;
   T *restrict pRms         = _pRmsLevel;
   const size_t numChannels = _numChannels;
   const float  coeff       = _rmsCoeff;
   const float  oneMinus    = 1.0f - coeff;
   int32_t      maxBits     = 0;

   // levels are non-negative, so their maximum is taken on the bits as signed integers
#pragma MUST_ITERATE(1, 64, )
   for (size_t ch = 0; ch < numChannels; ch++) {
      const float level = (coeff * pLevel[ch]) + (oneMinus * pRms[ch]); // NOLINT(MISRA.PTR.ARITH)
      pRms[ch]          = level;                                        // NOLINT(MISRA.PTR.ARITH)
      maxBits           = __max(maxBits, c7x::reinterpret<int32_t>(level));
   }
   _loudestLevel = c7x::reinterpret<float>(maxBits);
}

template <typename T> void NoiseGate<T>::linkPeakLevel() noexcept
{
   const float peak = _pChannelLevel[0];
   _loudestLevel    = peak * peak;
}

__INLINE_FUNC(updateGateState)
template <typename T> inline int32_t NoiseGate<T>::updateGateState() noexcept
{
   // open: count the hold down below the lower threshold, close at 0; closed: open above the upper threshold
   const int32_t isBelow   = static_cast<int32_t>(_level < _lowerThreshold);
   const int32_t isAbove   = static_cast<int32_t>(_level > _upperThreshold);
   const int32_t count     = (isBelow * (_holdCount - 1)) + ((1 - isBelow) * _holdBlocks);
   const int32_t isOpen    = (_isOpen * static_cast<int32_t>(count > 0)) + ((1 - _isOpen) * isAbove);
   _holdCount              = (_isOpen * count) + ((1 - _isOpen) * _holdBlocks);
   const int32_t isChanged = isOpen ^ _isOpen;
   _isOpen                 = isOpen;

   return isChanged;
}

template <typename T> void NoiseGate<T>::bypassCopy() noexcept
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

template <typename T> void *NoiseGate<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t NoiseGate<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *NoiseGate<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t NoiseGate<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void NoiseGate<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void NoiseGate<T>::execGate() noexcept
{
   // level of each channel over the frame: the average energy, or the peak magnitude for kPeak
   AUDIOLIB_subBlockStatistics_exec(_pHandleStats, _in.pBuf, _pChannelLevel);

   // one level for all channels (the loudest), so every channel opens and closes together
   (this->*_linkImpl)();

   // smooth that level with the attack and release times, so a short peak or dip does not switch the gate
   AUDIOLIB_envelopeDetector_exec(_pHandleLevel, &_loudestLevel, &_level);

   // open above the upper threshold; close when the level has stayed below the lower threshold for the hold time
   const int32_t isChanged = updateGateState();

   // start a new fade only when the decision changed
   (this->*_gainChangeImpl[isChanged])();

   // delay the audio by the lookahead, so the gate is already open when an onset reaches the output
   AUDIOLIB_delayNChannel_exec(_pHandleDelay, _in.pBuf, _state.pBuf, _pDelayed, _pDelayScratch);

   // apply the fading gain to the delayed audio
   AUDIOLIB_gainSmoothing_exec(_pHandleGain, _pDelayed, _out.pBuf);
}

template <typename T> void NoiseGate<T>::execBypass() noexcept { bypassCopy(); }

template <typename T> void NoiseGate<T>::exec() noexcept { (this->*_execImpl)(); }

template <typename T>
bool NoiseGate<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   NoiseGateTunableParams<T> params = _tunableParams;

   if (value == nullptr) {
      errorCtx.setNullPointerError("NoiseGate::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<NoiseGateParamId>(paramId)) {
      case NoiseGateParamId::kBypass:
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams", "Value size smaller than expected for kBypass");
         }
         else {
            (void) memcpy(&params.bypassMode, value, sizeof(uint32_t));
         }
         break;
      case NoiseGateParamId::kThresholdDb:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams",
                                              "Value size smaller than expected for kThresholdDb");
         }
         else {
            (void) memcpy(&params.thresholdDb, value, sizeof(float));
         }
         break;
      case NoiseGateParamId::kDeltaDb:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams", "Value size smaller than expected for kDeltaDb");
         }
         else {
            (void) memcpy(&params.deltaDb, value, sizeof(float));
         }
         break;
      case NoiseGateParamId::kHoldTime:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams", "Value size smaller than expected for kHoldTime");
         }
         else {
            (void) memcpy(&params.holdTime, value, sizeof(float));
         }
         break;
      case NoiseGateParamId::kAttackTime:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams",
                                              "Value size smaller than expected for kAttackTime");
         }
         else {
            (void) memcpy(&params.attackTime, value, sizeof(float));
         }
         break;
      case NoiseGateParamId::kReleaseTime:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams",
                                              "Value size smaller than expected for kReleaseTime");
         }
         else {
            (void) memcpy(&params.releaseTime, value, sizeof(float));
         }
         break;
      case NoiseGateParamId::kOpenTime:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams", "Value size smaller than expected for kOpenTime");
         }
         else {
            (void) memcpy(&params.openTime, value, sizeof(float));
         }
         break;
      case NoiseGateParamId::kCloseTime:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams",
                                              "Value size smaller than expected for kCloseTime");
         }
         else {
            (void) memcpy(&params.closeTime, value, sizeof(float));
         }
         break;
      case NoiseGateParamId::kFloorGain:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams",
                                              "Value size smaller than expected for kFloorGain");
         }
         else {
            (void) memcpy(&params.floorGain, value, sizeof(float));
         }
         break;
      case NoiseGateParamId::kAll:
         if (size < sizeof(NoiseGateTunableParams<T>)) {
            errorCtx.setInvalidParameterError("NoiseGate::setParams", "Value size smaller than expected for kAll");
         }
         else {
            (void) memcpy(&params, value, sizeof(NoiseGateTunableParams<T>));
         }
         break;
      default:
         errorCtx.setInvalidParameterError("NoiseGate::setParams", "Invalid paramId");
         break;
      }
   }

   // the levels, the gate state, the hold and the gain are kept; only a new floor or fade time restarts the fade
   if (errorCtx.isSuccess() && checkTunableParams(params, "NoiseGate::setParams", errorCtx)) {
      const bool isFadeChanged = (params.floorGain != _tunableParams.floorGain) ||
                                 (params.openTime != _tunableParams.openTime) ||
                                 (params.closeTime != _tunableParams.closeTime);
      const bool isBypassOn    = (_tunableParams.bypassMode == 0U) && (params.bypassMode != 0U);
      _tunableParams           = params;
      selectExec();
      if (static_cast<NoiseGateParamId>(paramId) != NoiseGateParamId::kBypass) {
         setCoeffs(errorCtx);
      }
      if (isFadeChanged && errorCtx.isSuccess()) {
         errorCtx.remapXLIBError(startGain(), "AUDIOLIB_gainSmoothing_set");
      }
      // switching bypass on clears the state, so the gate restarts fresh when bypass is switched off
      if (isBypassOn && errorCtx.isSuccess()) {
         resetState(errorCtx);
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool NoiseGate<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = sizeof(float);
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("NoiseGate::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<NoiseGateParamId>(paramId)) {
      case NoiseGateParamId::kBypass:
         expectedSize = sizeof(uint32_t);
         pSrc         = &_tunableParams.bypassMode;
         break;
      case NoiseGateParamId::kThresholdDb:
         pSrc = &_tunableParams.thresholdDb;
         break;
      case NoiseGateParamId::kDeltaDb:
         pSrc = &_tunableParams.deltaDb;
         break;
      case NoiseGateParamId::kHoldTime:
         pSrc = &_tunableParams.holdTime;
         break;
      case NoiseGateParamId::kAttackTime:
         pSrc = &_tunableParams.attackTime;
         break;
      case NoiseGateParamId::kReleaseTime:
         pSrc = &_tunableParams.releaseTime;
         break;
      case NoiseGateParamId::kOpenTime:
         pSrc = &_tunableParams.openTime;
         break;
      case NoiseGateParamId::kCloseTime:
         pSrc = &_tunableParams.closeTime;
         break;
      case NoiseGateParamId::kFloorGain:
         pSrc = &_tunableParams.floorGain;
         break;
      case NoiseGateParamId::kAll:
         expectedSize = sizeof(NoiseGateTunableParams<T>);
         pSrc         = &_tunableParams;
         break;
      default:
         errorCtx.setInvalidParameterError("NoiseGate::getParams", "Invalid paramId");
         break;
      }

      if (errorCtx.isSuccess()) {
         if (value == nullptr) {
            errorCtx.setNullPointerError("NoiseGate::getParams", "value pointer is null");
         }
         else if (*size < expectedSize) {
            errorCtx.setInvalidParameterError("NoiseGate::getParams", "Value size smaller than expected");
         }
         else {
            (void) memcpy(value, pSrc, expectedSize);
         }
         *size = expectedSize;
      }
   }

   return errorCtx.isSuccess();
}

template class NoiseGate<float>;

} // namespace AUDIOLIB
} // namespace TISP
