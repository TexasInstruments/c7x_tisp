// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <DSPLIB/TISP_DSPLIB_types.hpp>
#include <TISP_dynamicRangeCompressor.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

template <typename T>
DynamicRangeCompressor<T>::DynamicRangeCompressor(const TISP_BufDescList                       *pInputs,
                                                  const TISP_BufDescList                       *pOutputs,
                                                  const TISP_BufDescList                       *pStates,
                                                  void                                         *pScratch,
                                                  size_t                                        scratchBytes,
                                                  const DynamicRangeCompressorConfig           *pConfig,
                                                  const DynamicRangeCompressorTunableParams<T> *pDefaultTunableParams,
                                                  const char                                   *nodeName,
                                                  uint32_t                                      nodeId,
                                                  ErrorCtxt                                    &errorCtx)
    : _in{}, _out{}, _state{}, _config{}, _tunableParams{}, _numChannels{0}, _blockSize{0}, _rmsCoeff{0.0f},
      _attackCoeff{0.0f}, _releaseCoeff{0.0f}, _slope{0.0f}, _halfKnee{0.0f}, _kneeScale{0.0f}, _isLinked{0U},
      _pHandleStats{nullptr}, _pHandleDelayGain{nullptr}, _pHandleDeinterleave{nullptr}, _pRmsLevel{nullptr},
      _pGainDb{nullptr}, _pGainPrev{nullptr}, _pChannelLevel{nullptr}, _pLevel{nullptr}, _pGain{nullptr},
      _pPlanarIn{nullptr}, _pDelayGainScratch{nullptr}, _execImpl{nullptr}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("DynamicRangeCompressor constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("DynamicRangeCompressor constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else if (pScratch == nullptr) {
      errorCtx.setNullPointerError("DynamicRangeCompressor constructor", "scratch pointer pScratch is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   // only kRms keeps a level across frames, in a third row of state 1
   const bool isRms = (_config.levelDetector == static_cast<uint32_t>(DynamicRangeCompressorLevelDetector::kRms));
   const size_t numChannelStates = isRms ? 3U : 2U;
   if (errorCtx.isSuccess() &&
       TISP_checkBufDescList<T>(pInputs, 1U, 1U, "DynamicRangeCompressor constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "DynamicRangeCompressor constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, 2U, 2U, "DynamicRangeCompressor constructor (states)", errorCtx)) {
      _in          = pInputs->pDesc[0];
      _out         = pOutputs->pDesc[0];
      _state       = pStates->pDesc[0];
      // channels are columns when interleaved, rows otherwise
      _numChannels = (_in.isInterleave == 1U) ? _in.width : _in.height;
      _blockSize   = (_in.isInterleave == 1U) ? _in.height : _in.width;

      if (_out.isInterleave != _in.isInterleave) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor", "output 0 layout must match input 0");
      }
      else if ((_numChannels < 1U) || (_blockSize < 1U)) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor", "input must hold at least one sample");
      }
      else if (_numChannels > MAX_NUM_CHANNELS) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor",
                                           "number of channels must not exceed 64");
      }
      else if ((_out.width != _in.width) || (_out.height != _in.height)) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor",
                                           "output must have the input's width and height");
      }
      else if ((_config.samplingRate < 1) || (_config.samplingRate > 192000)) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor", "samplingRate is out of range");
      }
      else if (_config.levelDetector > static_cast<uint32_t>(DynamicRangeCompressorLevelDetector::kRms)) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor", "levelDetector must be 0, 1 or 2");
      }
      else if (!((_config.rmsTime >= 1e-05f) && (_config.rmsTime <= 10.0f))) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor", "rmsTime is out of range");
      }
      else if ((_config.lookaheadSamples < _blockSize) ||
               (_config.lookaheadSamples > static_cast<uint32_t>(_config.samplingRate))) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor",
                                           "lookaheadSamples must lie in blockSize .. samplingRate");
      }
      else if ((_state.height < _numChannels) ||
               (_state.pitchBytes != calcDelayLinePitch(_config.lookaheadSamples, _blockSize)) ||
               ((reinterpret_cast<uintptr_t>(_state.pBuf) % _state.pitchBytes) != 0U)) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor",
                                           "delay line must have one row of calcDelayLinePitch(lookaheadSamples, "
                                           "blockSize) bytes per channel, aligned to that pitch");
      }
      else if ((pStates->pDesc[1].height < numChannelStates) ||
               (pStates->pDesc[1].width < calcChannelStateWidth(_numChannels))) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor",
                                           "channel state must have 2 rows (3 for kRms) of "
                                           "calcChannelStateWidth(channels) elements");
      }
      else if (scratchBytes < calcScratchSize(_numChannels, _blockSize, _in.isInterleave)) {
         errorCtx.setInvalidParameterError("DynamicRangeCompressor constructor",
                                           "scratchBytes is smaller than calcScratchSize(channels, blockSize, "
                                           "isInterleave)");
      }
      else {
         (void) checkTunableParams(_tunableParams, "DynamicRangeCompressor constructor", errorCtx);
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,height=%zu,isInterleave=%u,levelDetector=%u,lookaheadSamples=%u", _in.width,
                      _in.height, static_cast<uint32_t>(_in.isInterleave), _config.levelDetector,
                      _config.lookaheadSamples);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      // one sub-block of the whole frame per channel: the average energy, or the peak magnitude for kPeak
      AUDIOLIB_subBlockStatistics_InitArgs statsInitArgs;
      statsInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
      statsInitArgs.subBlockSize = static_cast<uint32_t>(_blockSize);
      statsInitArgs.streamMode   = AUDIOLIB_SUBBLOCKSTATISTICS_STREAM_OFF;

      // the lookahead delay and the ramped gain in one pass; the delay line is a ring per channel (circular mode)
      AUDIOLIB_delayNChannelGain_InitArgs delayGainInitArgs;
      delayGainInitArgs.funcStyle  = AUDIOLIB_FUNCTION_OPTIMIZED;
      delayGainInitArgs.interleave = _in.isInterleave;
      delayGainInitArgs.mode       = AUDIOLIB_DELAYNCHANNELGAIN_MODE_CIRCULAR;
      delayGainInitArgs.numSamples = static_cast<uint32_t>(_blockSize);
      for (size_t ch = 0; ch < _numChannels; ch++) {
         delayGainInitArgs.delaySize[ch] = _config.lookaheadSamples;
      }

      // interleaved input reaches the level detector as a planar copy in scratch, channels as rows
      DSPLIB_deinterleaveInitArgs deinterleaveInitArgs;
      deinterleaveInitArgs.funcStyle = DSPLIB_FUNCTION_OPTIMIZED;

      _handleStats     = make_unique_handle<char>(AUDIOLIB_subBlockStatistics_getHandleSize(&statsInitArgs));
      _handleDelayGain = make_unique_handle<char>(AUDIOLIB_delayNChannelGain_getHandleSize(&delayGainInitArgs));
      if (_in.isInterleave == 1U) {
         _handleDeinterleave = make_unique_handle<char>(DSPLIB_deinterleave_getHandleSize(&deinterleaveInitArgs));
      }

      if (!_handleStats || !_handleDelayGain || ((_in.isInterleave == 1U) && !_handleDeinterleave)) {
         errorCtx.setMemoryError("DynamicRangeCompressor constructor", "failed to allocate compressor handles");
      }
      else {
         const TISP_BufDesc2D &channelState = pStates->pDesc[1];
         const size_t          rowLength    = alignElements(_numChannels);
         _pHandleStats                      = _handleStats.get();
         _pHandleDelayGain                  = _handleDelayGain.get();
         _pGainDb                           = static_cast<T *>(channelState.pBuf);
         _pGainPrev = reinterpret_cast<T *>(&static_cast<uint8_t *>(channelState.pBuf)[channelState.pitchBytes]);
         if (isRms) {
            _pRmsLevel =
                reinterpret_cast<T *>(&static_cast<uint8_t *>(channelState.pBuf)[2U * channelState.pitchBytes]);
         }
         _pChannelLevel = static_cast<T *>(pScratch);
         _pLevel        = &_pChannelLevel[rowLength]; // NOLINT(MISRA.PTR.ARITH)
         _pGain         = &_pLevel[rowLength];        // NOLINT(MISRA.PTR.ARITH)

         AUDIOLIB_bufParams2D_t bufParamsIn    = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsStats = bufParamsIn;
         AUDIOLIB_bufParams2D_t bufParamsOut   = TISP_toAudiolibBufParams2D<T>(_out);
         AUDIOLIB_bufParams2D_t bufParamsState = TISP_toAudiolibBufParams2D<T>(_state);
         AUDIOLIB_bufParams2D_t bufParamsChannel;
         bufParamsChannel.data_type = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);
         bufParamsChannel.dim_x     = 1U;
         bufParamsChannel.dim_y     = static_cast<uint32_t>(_numChannels);
         bufParamsChannel.stride_y  = static_cast<int32_t>(sizeof(T));

         if (_in.isInterleave == 1U) {
            // after the three rows: the planar copy, C rows of alignElements(B), then the kernel's interleaved scratch
            const size_t planarPitch = alignElements(_blockSize) * sizeof(T);
            _pHandleDeinterleave     = _handleDeinterleave.get();
            _pPlanarIn               = &_pGain[rowLength];                                    // NOLINT(MISRA.PTR.ARITH)
            _pDelayGainScratch       = &_pPlanarIn[_numChannels * alignElements(_blockSize)]; // NOLINT(MISRA.PTR.ARITH)

            DSPLIB_bufParams2D_t bufParamsDeinterleaveIn;
            bufParamsDeinterleaveIn.data_type = DSPLIB::DSPLIB_element_dType<T>::value;
            bufParamsDeinterleaveIn.dim_x     = static_cast<uint32_t>(_numChannels);
            bufParamsDeinterleaveIn.dim_y     = static_cast<uint32_t>(_blockSize);
            bufParamsDeinterleaveIn.stride_y  = static_cast<int32_t>(_in.pitchBytes);

            DSPLIB_bufParams2D_t bufParamsDeinterleaveOut;
            bufParamsDeinterleaveOut.data_type = DSPLIB::DSPLIB_element_dType<T>::value;
            bufParamsDeinterleaveOut.dim_x     = static_cast<uint32_t>(_blockSize);
            bufParamsDeinterleaveOut.dim_y     = static_cast<uint32_t>(_numChannels);
            bufParamsDeinterleaveOut.stride_y  = static_cast<int32_t>(planarPitch);

            DSPLIB_STATUS deinterleaveStatus = DSPLIB_deinterleave_init_checkParams(
                _pHandleDeinterleave, &bufParamsDeinterleaveIn, &bufParamsDeinterleaveOut, &deinterleaveInitArgs);
            if (errorCtx.remapXLIBError(deinterleaveStatus, "DSPLIB_deinterleave_init_checkParams")) {
               deinterleaveStatus = DSPLIB_deinterleave_init(_pHandleDeinterleave, &bufParamsDeinterleaveIn,
                                                             &bufParamsDeinterleaveOut, &deinterleaveInitArgs);
               errorCtx.remapXLIBError(deinterleaveStatus, "DSPLIB_deinterleave_init");
            }

            bufParamsStats.dim_x    = static_cast<uint32_t>(_blockSize);
            bufParamsStats.dim_y    = static_cast<uint32_t>(_numChannels);
            bufParamsStats.stride_y = static_cast<int32_t>(planarPitch);
         }

         AUDIOLIB_STATUS status = AUDIOLIB_SUCCESS;
         if (errorCtx.isSuccess()) {
            status = AUDIOLIB_subBlockStatistics_init_checkParams(_pHandleStats, &bufParamsStats, &bufParamsChannel,
                                                                  &statsInitArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_subBlockStatistics_init_checkParams")) {
               status =
                   AUDIOLIB_subBlockStatistics_init(_pHandleStats, &bufParamsStats, &bufParamsChannel, &statsInitArgs);
            }
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_subBlockStatistics_init")) {
               const bool isPeak =
                   (_config.levelDetector == static_cast<uint32_t>(DynamicRangeCompressorLevelDetector::kPeak));
               AUDIOLIB_subBlockStatistics_SetArgs statsSetArgs;
               statsSetArgs.flagPerChanStats = 1U;
               statsSetArgs.statisticsType   = isPeak ? AUDIOLIB_STAT_MAX_ABS : AUDIOLIB_STAT_AVG_ENERGY;
               statsSetArgs.funcStyle        = AUDIOLIB_FUNCTION_OPTIMIZED;
               status                        = AUDIOLIB_subBlockStatistics_set(_pHandleStats, &statsSetArgs);
               errorCtx.remapXLIBError(status, "AUDIOLIB_subBlockStatistics_set");
            }
         }

         if (errorCtx.isSuccess()) {
            status = AUDIOLIB_delayNChannelGain_init_checkParams(_pHandleDelayGain, &bufParamsIn, &bufParamsState,
                                                                 &bufParamsOut, &delayGainInitArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_delayNChannelGain_init_checkParams")) {
               status = AUDIOLIB_delayNChannelGain_init(_pHandleDelayGain, &bufParamsIn, &bufParamsState,
                                                        &bufParamsOut, &delayGainInitArgs);
               errorCtx.remapXLIBError(status, "AUDIOLIB_delayNChannelGain_init");
            }
         }

         if (errorCtx.isSuccess()) {
            // the kRms one-pole 1 - exp(-B / (fs * rmsTime))
            if (isRms) {
               _rmsCoeff = static_cast<float>(
                   1.0 - std::exp(-static_cast<double>(_blockSize) /
                                  (static_cast<double>(_config.samplingRate) * static_cast<double>(_config.rmsTime))));
            }
            setCoeffs();
            cleanInternalBuffers();
            selectExec();
         }
      }
   }
}

template <typename T>
bool DynamicRangeCompressor<T>::checkTunableParams(const DynamicRangeCompressorTunableParams<T> &params,
                                                   const char                                   *funcName,
                                                   ErrorCtxt                                    &errorCtx) noexcept
{
   if (params.bypassMode > 1U) {
      errorCtx.setInvalidParameterError(funcName, "bypass mode must be either zero or one");
   }
   else if (params.linkMode > 1U) {
      errorCtx.setInvalidParameterError(funcName, "linkMode must be either zero or one");
   }
   else if (!((params.thresholdDb >= -100.0f) && (params.thresholdDb <= 20.0f))) {
      errorCtx.setInvalidParameterError(funcName, "thresholdDb is out of range");
   }
   else if (!((params.ratio >= 1.0f) && (params.ratio <= 100.0f))) {
      errorCtx.setInvalidParameterError(funcName, "ratio is out of range");
   }
   else if (!((params.kneeDb >= 0.0f) && (params.kneeDb <= 40.0f))) {
      errorCtx.setInvalidParameterError(funcName, "kneeDb is out of range");
   }
   else if (!((params.attackTime >= 1e-05f) && (params.attackTime <= 10.0f))) {
      errorCtx.setInvalidParameterError(funcName, "attackTime is out of range");
   }
   else if (!((params.releaseTime >= 1e-05f) && (params.releaseTime <= 10.0f))) {
      errorCtx.setInvalidParameterError(funcName, "releaseTime is out of range");
   }
   else if (!((params.makeupDb >= -40.0f) && (params.makeupDb <= 40.0f))) {
      errorCtx.setInvalidParameterError(funcName, "makeupDb is out of range");
   }
   else {
      /* Nothing to do here */
   }

   return errorCtx.isSuccess();
}

template <typename T> size_t DynamicRangeCompressor<T>::alignElements(size_t numElements) noexcept
{
   constexpr size_t alignElems = TISP_SE_SA_ALIGN_BYTES / sizeof(T);

   return ((numElements + alignElems - 1U) / alignElems) * alignElems;
}

template <typename T>
size_t DynamicRangeCompressor<T>::calcScratchSize(size_t numChannels, size_t numSamples, uint8_t isInterleave) noexcept
{
   // interleaved adds the planar copy (C rows of alignElements(B)) and the kernel's scratch (alignElements(C) x B)
   const size_t interleaveElements =
       (isInterleave == 1U) ? ((numChannels * alignElements(numSamples)) + (alignElements(numChannels) * numSamples))
                            : 0U;

   return ((3U * alignElements(numChannels)) + interleaveElements) * sizeof(T);
}

template <typename T> size_t DynamicRangeCompressor<T>::calcChannelStateWidth(size_t numChannels) noexcept
{
   return alignElements(numChannels);
}

template <typename T>
size_t DynamicRangeCompressor<T>::calcDelayLinePitch(uint32_t lookaheadSamples, size_t blockSize) noexcept
{
   // the smallest power of two, of at least the kernel's minimum ring, that holds lookaheadSamples + blockSize
   const size_t rowBytes = (static_cast<size_t>(lookaheadSamples) + blockSize) * sizeof(T);
   size_t       pitch    = AUDIOLIB_DELAYNCHANNELGAIN_RING_MIN_BYTES;
   while (pitch < rowBytes) {
      pitch *= 2U;
   }

   return pitch;
}

template <typename T> void DynamicRangeCompressor<T>::setCoeffs() noexcept
{
   // the attack and release coefficients act once per frame: 1 - exp(-B / (fs * time))
   const double frameSamples = static_cast<double>(_blockSize);
   const double samplingRate = static_cast<double>(_config.samplingRate);
   _attackCoeff              = static_cast<float>(
       1.0 - std::exp(-frameSamples / (samplingRate * static_cast<double>(_tunableParams.attackTime))));
   _releaseCoeff = static_cast<float>(
       1.0 - std::exp(-frameSamples / (samplingRate * static_cast<double>(_tunableParams.releaseTime))));
   _slope     = (1.0f / _tunableParams.ratio) - 1.0f;
   _halfKnee  = _tunableParams.kneeDb * 0.5f;
   _kneeScale = (_tunableParams.kneeDb > 0.0f) ? (1.0f / (2.0f * _tunableParams.kneeDb)) : 0.0f;
   _isLinked  = (_tunableParams.linkMode == 0U) ? 1U : 0U;
}

template <typename T> void DynamicRangeCompressor<T>::selectExec() noexcept
{
   if (_tunableParams.bypassMode != 0U) {
      _execImpl = &DynamicRangeCompressor::bypassCopy;
   }
   else if (_in.isInterleave == 1U) {
      if (_config.levelDetector == static_cast<uint32_t>(DynamicRangeCompressorLevelDetector::kPeak)) {
         _execImpl = &DynamicRangeCompressor::execPeakInterleave;
      }
      else if (_config.levelDetector == static_cast<uint32_t>(DynamicRangeCompressorLevelDetector::kRms)) {
         _execImpl = &DynamicRangeCompressor::execRmsInterleave;
      }
      else {
         _execImpl = &DynamicRangeCompressor::execEnergyInterleave;
      }
   }
   else if (_config.levelDetector == static_cast<uint32_t>(DynamicRangeCompressorLevelDetector::kPeak)) {
      _execImpl = &DynamicRangeCompressor::execPeak;
   }
   else if (_config.levelDetector == static_cast<uint32_t>(DynamicRangeCompressorLevelDetector::kRms)) {
      _execImpl = &DynamicRangeCompressor::execRms;
   }
   else {
      _execImpl = &DynamicRangeCompressor::execEnergy;
   }
}

template <typename T> void DynamicRangeCompressor<T>::cleanInternalBuffers() noexcept
{
   // the whole ring of every channel, so the delayed samples are 0 wherever the ring position stands
   (void) memset(_state.pBuf, 0, _numChannels * _state.pitchBytes);
   if (_pRmsLevel != nullptr) {
      (void) memset(_pRmsLevel, 0, _numChannels * sizeof(T));
   }

   // the gain starts where silence leaves it, G = makeupDb, and the first frame ramps from the same gain,
   // 10^(makeupDb / 20) taken in double and rounded once
   T      *pGainDb    = _pGainDb;
   T      *pGainPrev  = _pGainPrev;
   const T makeupGain = static_cast<T>(std::pow(10.0, static_cast<double>(_tunableParams.makeupDb) / 20.0));
   const size_t rowLength  = alignElements(_numChannels);
   for (size_t ch = 0; ch < rowLength; ch++) {
      pGainDb[ch]   = _tunableParams.makeupDb; // NOLINT(MISRA.PTR.ARITH)
      pGainPrev[ch] = makeupGain;              // NOLINT(MISRA.PTR.ARITH)
   }
}

__INLINE_FUNC(updateEnergyLevels)
template <typename T> inline float DynamicRangeCompressor<T>::updateEnergyLevels() noexcept
{
   const T *restrict pChannelLevel = _pChannelLevel;
   T *restrict pLevel              = _pLevel;
   const size_t numChannels        = _numChannels;
   int32_t      maxBits            = 0;

   // the power is the energy. Energies are non-negative, so their maximum is taken on the bits as signed integers.
   // Each power is clamped to [0, FLT_MAX] on its bits (a NaN of either sign or Inf becomes FLT_MAX), so the link in
   // updateGain stays finite
#pragma MUST_ITERATE(1, 64, )
   for (size_t ch = 0; ch < numChannels; ch++) {
      const int32_t bits = __min(c7x::reinterpret<int32_t>(pChannelLevel[ch]) & 0x7FFFFFFF, 0x7F7FFFFF); // NOLINT
      pLevel[ch]         = c7x::reinterpret<float>(bits); // NOLINT(MISRA.PTR.ARITH)
      maxBits            = __max(maxBits, bits);
   }

   // 1e-30 keeps the dB of a silent channel finite. Linked, every channel takes the loudest power (selected in
   // updateGain)
   return static_cast<float>(_isLinked) * (c7x::reinterpret<float>(maxBits) + 1e-30f);
}

__INLINE_FUNC(updateRmsLevels)
template <typename T> inline float DynamicRangeCompressor<T>::updateRmsLevels() noexcept
{
   const T *restrict pChannelLevel = _pChannelLevel;
   T *restrict pRms                = _pRmsLevel;
   T *restrict pLevel              = _pLevel;
   const size_t numChannels        = _numChannels;
   const float  coeff              = _rmsCoeff;
   const float  oneMinus           = 1.0f - coeff;
   int32_t      maxBits            = 0;

   // levels are non-negative, so their maximum is taken on the bits as signed integers. The kept level is clamped
   // to [0, FLT_MAX] on its bits (a NaN of either sign or Inf becomes FLT_MAX), so it decays again after a bad frame
#pragma MUST_ITERATE(1, 64, )
   for (size_t ch = 0; ch < numChannels; ch++) {
      const float   level = (coeff * pChannelLevel[ch]) + (oneMinus * pRms[ch]); // NOLINT(MISRA.PTR.ARITH)
      const int32_t bits  = __min(c7x::reinterpret<int32_t>(level) & 0x7FFFFFFF, 0x7F7FFFFF);
      pRms[ch]            = c7x::reinterpret<float>(bits); // NOLINT(MISRA.PTR.ARITH)
      pLevel[ch]          = c7x::reinterpret<float>(bits); // NOLINT(MISRA.PTR.ARITH)
      maxBits             = __max(maxBits, bits);
   }

   // the power is the level; 1e-30 keeps the dB of a silent channel finite. Linked, every channel takes the loudest
   // power (selected in updateGain)
   return static_cast<float>(_isLinked) * (c7x::reinterpret<float>(maxBits) + 1e-30f);
}

__INLINE_FUNC(updatePeakLevels)
template <typename T> inline float DynamicRangeCompressor<T>::updatePeakLevels() noexcept
{
   const T *restrict pChannelLevel = _pChannelLevel;
   T *restrict pLevel              = _pLevel;
   const size_t numChannels        = _numChannels;
   int32_t      maxBits            = 0;

   // the power is half the squared peak, p^2 / 2, clamped to [0, FLT_MAX] on its bits (a NaN of either sign or Inf
   // becomes FLT_MAX), so the link in updateGain stays finite; powers are non-negative, so their maximum is taken on
   // the bits as signed integers
#pragma MUST_ITERATE(1, 64, )
   for (size_t ch = 0; ch < numChannels; ch++) {
      const float   peak = pChannelLevel[ch]; // NOLINT(MISRA.PTR.ARITH)
      const int32_t bits = __min(c7x::reinterpret<int32_t>(peak * (0.5f * peak)) & 0x7FFFFFFF, 0x7F7FFFFF);
      pLevel[ch]         = c7x::reinterpret<float>(bits); // NOLINT(MISRA.PTR.ARITH)
      maxBits            = __max(maxBits, bits);
   }

   // 1e-30 keeps the dB of a silent channel finite. Linked, every channel takes the loudest power (selected in
   // updateGain)
   return static_cast<float>(_isLinked) * (c7x::reinterpret<float>(maxBits) + 1e-30f);
}

__INLINE_FUNC(updateGain)
template <typename T> inline void DynamicRangeCompressor<T>::updateGain(float linkedPower) noexcept
{
   using vec  = c7x::float_vec;
   using ivec = c7x::int_vec;

   const int32_t lanes        = static_cast<int32_t>(c7x::element_count_of<vec>::value);
   const int32_t numChannels  = static_cast<int32_t>(_numChannels);
   const int32_t numVectors   = (numChannels + lanes - 1) / lanes;
   const vec     thresholdDb  = (vec) _tunableParams.thresholdDb;   // NOLINT(MISRA.C_CAST)
   const vec     kneeDb       = (vec) _tunableParams.kneeDb;        // NOLINT(MISRA.C_CAST)
   const vec     makeupDb     = (vec) _tunableParams.makeupDb;      // NOLINT(MISRA.C_CAST)
   const vec     halfKnee     = (vec) _halfKnee;                    // NOLINT(MISRA.C_CAST)
   const vec     kneeScale    = (vec) _kneeScale;                   // NOLINT(MISRA.C_CAST)
   const vec     slope        = (vec) _slope;                       // NOLINT(MISRA.C_CAST)
   const vec     releaseCoeff = (vec) _releaseCoeff;                // NOLINT(MISRA.C_CAST)
   const vec     coeffStep    = (vec) (_attackCoeff - _releaseCoeff); // NOLINT(MISRA.C_CAST)
   const vec     linked       = (vec) linkedPower;                  // NOLINT(MISRA.C_CAST)
   const vec     silence      = (vec) 1e-30f;                       // NOLINT(MISRA.C_CAST)
   const vec     zero         = (vec) 0.0f;                         // NOLINT(MISRA.C_CAST)
   const vec     one          = (vec) 1.0f;                         // NOLINT(MISRA.C_CAST)
   const ivec    mantissaMask = (ivec) 0x007FFFFF;                  // NOLINT(MISRA.C_CAST)
   const ivec    exponentOne  = (ivec) 0x3F800000;                  // NOLINT(MISRA.C_CAST)
   const ivec    exponentBias = (ivec) 127;                         // NOLINT(MISRA.C_CAST)
   const ivec    exponentStep = (ivec) 8388608;                     // NOLINT(MISRA.C_CAST)
   const vec     log2C3       = (vec) -0.0828558035f;               // NOLINT(MISRA.C_CAST)
   const vec     log2C2       = (vec) 0.321871447f;                 // NOLINT(MISRA.C_CAST)
   const vec     log2C1       = (vec) 0.677739137f;                 // NOLINT(MISRA.C_CAST)
   const vec     log2C0       = (vec) 1.43863745f;                  // NOLINT(MISRA.C_CAST)
   const vec     dbPerLog2    = (vec) 3.010299957f;                 // NOLINT(MISRA.C_CAST)
   const vec     log2PerDb    = (vec) 0.1660964047f;                // NOLINT(MISRA.C_CAST)
   const vec     roundShift   = (vec) 12582912.0f;                  // NOLINT(MISRA.C_CAST)
   const vec     exp2C4       = (vec) 0.00967604675f;               // NOLINT(MISRA.C_CAST)
   const vec     exp2C3       = (vec) 0.0559221193f;                // NOLINT(MISRA.C_CAST)
   const vec     exp2C2       = (vec) 0.240221072f;                 // NOLINT(MISRA.C_CAST)
   const vec     exp2C1       = (vec) 0.693121024f;                 // NOLINT(MISRA.C_CAST)
   const vec     exp2C0       = (vec) 1.00000008f;                  // NOLINT(MISRA.C_CAST)
   const vec *restrict pLevel = reinterpret_cast<const vec *>(_pLevel);
   vec *restrict pGainDb      = reinterpret_cast<vec *>(_pGainDb);
   const __vpred linkedLanes  = __mask_int(static_cast<uint32_t>(lanes) * _isLinked);
   vec *restrict pGain        = reinterpret_cast<vec *>(_pGain);

   // the rows hold whole vectors; lanes past the last channel take level 1 (0 dB). A comparison selects 0 or 1,
   // and x + d * s selects x or x + d as in the scalar model
#pragma MUST_ITERATE(1, 8, )
   for (int32_t v = 0; v < numVectors; v++) {
      // the level after the link: the loudest power while linked, else the channel's own; 1e-30 keeps the dB of a
      // silent channel finite
      const vec level = __select(linkedLanes, linked, pLevel[v] + silence); // NOLINT(MISRA.PTR.ARITH)

      // level in dB = 10 log10(2) * log2(level): log2 = e + x * cubic(x) from the bits, m = 1 + x in [1, 2). The
      // levels lie in 1e-30 .. FLT_MAX, so the level in dB lies in -300 .. 385 dB
      const __vpred isChannel = __mask_int(static_cast<uint32_t>(__min(numChannels - (v * lanes), lanes)));
      const ivec    bits      = c7x::reinterpret<ivec>(__select(isChannel, level, one));
      const vec     x         = c7x::reinterpret<vec>((bits & mantissaMask) | exponentOne) - one;
      const vec     e         = __int_to_float((bits >> 23) - exponentBias);
      const vec     log2Lev   = e + (x * (((((log2C3 * x) + log2C2) * x) - log2C1) * x + log2C0));
      const vec     levelDb   = dbPerLog2 * log2Lev;

      // gain law and one attack/release step in dB
      const vec gainDb   = pGainDb[v]; // NOLINT(MISRA.PTR.ARITH)
      const vec knee     = __min(__max((levelDb - thresholdDb) + halfKnee, zero), kneeDb);
      const vec over     = __max((levelDb - thresholdDb) - halfKnee, zero);
      const vec targetDb = (slope * (((knee * knee) * kneeScale) + over)) + makeupDb;
      const vec isAttack = __select(__cmp_lt_pred(targetDb, gainDb), one, zero);
      const vec coeff    = releaseCoeff + (coeffStep * isAttack);
      pGainDb[v]         = gainDb + (coeff * (targetDb - gainDb)); // NOLINT(MISRA.PTR.ARITH)
   }

   // linear gain 10^(G / 20) = 2^t = 2^n * 2^f, t = G * log2(10) / 20, n = round(t), f in [-0.5, 0.5]: a quartic
   // for 2^f, n added to its exponent. The bounded level keeps G in -541 .. 40 dB, so 2^t is a normal float
#pragma MUST_ITERATE(1, 8, )
   for (int32_t v = 0; v < numVectors; v++) {
      const vec t = pGainDb[v] * log2PerDb; // NOLINT(MISRA.PTR.ARITH)
      const vec n = (t + roundShift) - roundShift;
      const vec f = t - n;
      const vec p = ((((((exp2C4 * f) + exp2C3) * f) + exp2C2) * f + exp2C1) * f) + exp2C0;
      pGain[v]    = c7x::reinterpret<vec>(c7x::reinterpret<ivec>(p) + (__float_to_int(n) * exponentStep)); // NOLINT
   }
}

template <typename T> void DynamicRangeCompressor<T>::bypassCopy() noexcept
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

template <typename T> void *DynamicRangeCompressor<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t DynamicRangeCompressor<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *DynamicRangeCompressor<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t DynamicRangeCompressor<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void DynamicRangeCompressor<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void DynamicRangeCompressor<T>::execEnergy() noexcept
{
   // level of each channel over the frame: the average energy
   AUDIOLIB_subBlockStatistics_exec(_pHandleStats, _in.pBuf, _pChannelLevel);
   // the power of each channel is its block energy; linked, every channel takes the loudest channel's power, so all
   // channels get the same gain
   const float linkedPower = updateEnergyLevels();

   // the level in dB, the gain law and one attack/release step in dB, and the linear gain of this frame
   updateGain(linkedPower);

   // the audio delayed by the lookahead, so the gain is already down when a loud onset reaches the output, times the
   // gain ramped across the frame from the last frame's gain to this one
   AUDIOLIB_delayNChannelGain_exec(_pHandleDelayGain, _in.pBuf, _pGain, _pGainPrev, _state.pBuf, _out.pBuf,
                                   nullptr);
}

template <typename T> void DynamicRangeCompressor<T>::execRms() noexcept
{
   // level of each channel over the frame: the average energy
   AUDIOLIB_subBlockStatistics_exec(_pHandleStats, _in.pBuf, _pChannelLevel);
   // the power of each channel is its smoothed RMS level; linked, every channel takes the loudest channel's power
   const float linkedPower = updateRmsLevels();

   // the level in dB, the gain law and one attack/release step in dB, and the linear gain of this frame
   updateGain(linkedPower);

   // the delayed audio times the gain ramped across the frame
   AUDIOLIB_delayNChannelGain_exec(_pHandleDelayGain, _in.pBuf, _pGain, _pGainPrev, _state.pBuf, _out.pBuf,
                                   nullptr);
}

template <typename T> void DynamicRangeCompressor<T>::execPeak() noexcept
{
   // level of each channel over the frame: the peak magnitude
   AUDIOLIB_subBlockStatistics_exec(_pHandleStats, _in.pBuf, _pChannelLevel);
   // the power of each channel is half its squared peak; linked, every channel takes the loudest channel's power
   const float linkedPower = updatePeakLevels();

   // the level in dB, the gain law and one attack/release step in dB, and the linear gain of this frame
   updateGain(linkedPower);

   // the delayed audio times the gain ramped across the frame
   AUDIOLIB_delayNChannelGain_exec(_pHandleDelayGain, _in.pBuf, _pGain, _pGainPrev, _state.pBuf, _out.pBuf,
                                   nullptr);
}

template <typename T> void DynamicRangeCompressor<T>::execEnergyInterleave() noexcept
{
   // the channels as rows for the level detector; the delay and the gain run on the interleaved input
   DSPLIB_deinterleave_exec(_pHandleDeinterleave, _in.pBuf, _pPlanarIn);
   AUDIOLIB_subBlockStatistics_exec(_pHandleStats, _pPlanarIn, _pChannelLevel);
   const float linkedPower = updateEnergyLevels();

   updateGain(linkedPower);

   AUDIOLIB_delayNChannelGain_exec(_pHandleDelayGain, _in.pBuf, _pGain, _pGainPrev, _state.pBuf, _out.pBuf,
                                   _pDelayGainScratch);
}

template <typename T> void DynamicRangeCompressor<T>::execRmsInterleave() noexcept
{
   // as execRms, with the level detector reading the planar copy
   DSPLIB_deinterleave_exec(_pHandleDeinterleave, _in.pBuf, _pPlanarIn);
   AUDIOLIB_subBlockStatistics_exec(_pHandleStats, _pPlanarIn, _pChannelLevel);
   const float linkedPower = updateRmsLevels();

   updateGain(linkedPower);

   AUDIOLIB_delayNChannelGain_exec(_pHandleDelayGain, _in.pBuf, _pGain, _pGainPrev, _state.pBuf, _out.pBuf,
                                   _pDelayGainScratch);
}

template <typename T> void DynamicRangeCompressor<T>::execPeakInterleave() noexcept
{
   // as execPeak, with the level detector reading the planar copy
   DSPLIB_deinterleave_exec(_pHandleDeinterleave, _in.pBuf, _pPlanarIn);
   AUDIOLIB_subBlockStatistics_exec(_pHandleStats, _pPlanarIn, _pChannelLevel);
   const float linkedPower = updatePeakLevels();

   updateGain(linkedPower);

   AUDIOLIB_delayNChannelGain_exec(_pHandleDelayGain, _in.pBuf, _pGain, _pGainPrev, _state.pBuf, _out.pBuf,
                                   _pDelayGainScratch);
}

template <typename T> void DynamicRangeCompressor<T>::exec() noexcept { (this->*_execImpl)(); }

template <typename T>
bool DynamicRangeCompressor<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   DynamicRangeCompressorTunableParams<T> params = _tunableParams;

   if (value == nullptr) {
      errorCtx.setNullPointerError("DynamicRangeCompressor::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<DynamicRangeCompressorParamId>(paramId)) {
      case DynamicRangeCompressorParamId::kBypass:
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams",
                                              "Value size smaller than expected for kBypass");
         }
         else {
            (void) memcpy(&params.bypassMode, value, sizeof(uint32_t));
         }
         break;
      case DynamicRangeCompressorParamId::kThresholdDb:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams",
                                              "Value size smaller than expected for kThresholdDb");
         }
         else {
            (void) memcpy(&params.thresholdDb, value, sizeof(float));
         }
         break;
      case DynamicRangeCompressorParamId::kRatio:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams",
                                              "Value size smaller than expected for kRatio");
         }
         else {
            (void) memcpy(&params.ratio, value, sizeof(float));
         }
         break;
      case DynamicRangeCompressorParamId::kKneeDb:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams",
                                              "Value size smaller than expected for kKneeDb");
         }
         else {
            (void) memcpy(&params.kneeDb, value, sizeof(float));
         }
         break;
      case DynamicRangeCompressorParamId::kAttackTime:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams",
                                              "Value size smaller than expected for kAttackTime");
         }
         else {
            (void) memcpy(&params.attackTime, value, sizeof(float));
         }
         break;
      case DynamicRangeCompressorParamId::kReleaseTime:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams",
                                              "Value size smaller than expected for kReleaseTime");
         }
         else {
            (void) memcpy(&params.releaseTime, value, sizeof(float));
         }
         break;
      case DynamicRangeCompressorParamId::kMakeupDb:
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams",
                                              "Value size smaller than expected for kMakeupDb");
         }
         else {
            (void) memcpy(&params.makeupDb, value, sizeof(float));
         }
         break;
      case DynamicRangeCompressorParamId::kLinkMode:
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams",
                                              "Value size smaller than expected for kLinkMode");
         }
         else {
            (void) memcpy(&params.linkMode, value, sizeof(uint32_t));
         }
         break;
      case DynamicRangeCompressorParamId::kAll:
         if (size < sizeof(DynamicRangeCompressorTunableParams<T>)) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else {
            (void) memcpy(&params, value, sizeof(DynamicRangeCompressorTunableParams<T>));
         }
         break;
      default:
         errorCtx.setInvalidParameterError("DynamicRangeCompressor::setParams", "Invalid paramId");
         break;
      }
   }

   // the levels, the gain and the delay line are kept
   if (errorCtx.isSuccess() && checkTunableParams(params, "DynamicRangeCompressor::setParams", errorCtx)) {
      const bool isBypassOn = (_tunableParams.bypassMode == 0U) && (params.bypassMode != 0U);
      _tunableParams        = params;
      selectExec();
      if (static_cast<DynamicRangeCompressorParamId>(paramId) != DynamicRangeCompressorParamId::kBypass) {
         setCoeffs();
      }
      // switching bypass on clears the state, so the compressor restarts fresh when bypass is switched off
      if (isBypassOn) {
         cleanInternalBuffers();
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool DynamicRangeCompressor<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = sizeof(float);
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("DynamicRangeCompressor::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<DynamicRangeCompressorParamId>(paramId)) {
      case DynamicRangeCompressorParamId::kBypass:
         expectedSize = sizeof(uint32_t);
         pSrc         = &_tunableParams.bypassMode;
         break;
      case DynamicRangeCompressorParamId::kThresholdDb:
         pSrc = &_tunableParams.thresholdDb;
         break;
      case DynamicRangeCompressorParamId::kRatio:
         pSrc = &_tunableParams.ratio;
         break;
      case DynamicRangeCompressorParamId::kKneeDb:
         pSrc = &_tunableParams.kneeDb;
         break;
      case DynamicRangeCompressorParamId::kAttackTime:
         pSrc = &_tunableParams.attackTime;
         break;
      case DynamicRangeCompressorParamId::kReleaseTime:
         pSrc = &_tunableParams.releaseTime;
         break;
      case DynamicRangeCompressorParamId::kMakeupDb:
         pSrc = &_tunableParams.makeupDb;
         break;
      case DynamicRangeCompressorParamId::kLinkMode:
         expectedSize = sizeof(uint32_t);
         pSrc         = &_tunableParams.linkMode;
         break;
      case DynamicRangeCompressorParamId::kAll:
         expectedSize = sizeof(DynamicRangeCompressorTunableParams<T>);
         pSrc         = &_tunableParams;
         break;
      default:
         errorCtx.setInvalidParameterError("DynamicRangeCompressor::getParams", "Invalid paramId");
         break;
      }

      if (errorCtx.isSuccess()) {
         if (value == nullptr) {
            errorCtx.setNullPointerError("DynamicRangeCompressor::getParams", "value pointer is null");
         }
         else if (*size < expectedSize) {
            errorCtx.setInvalidParameterError("DynamicRangeCompressor::getParams", "Value size smaller than expected");
         }
         else {
            (void) memcpy(value, pSrc, expectedSize);
         }
         *size = expectedSize;
      }
   }

   return errorCtx.isSuccess();
}

template class DynamicRangeCompressor<float>;

} // namespace AUDIOLIB
} // namespace TISP
