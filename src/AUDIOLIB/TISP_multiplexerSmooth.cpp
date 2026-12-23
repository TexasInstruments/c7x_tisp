// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include "common/AUDIOLIB_types.h"
#include "drivers/hw_include/csl_types.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <DSPLIB/TISP_DSPLIB_types.hpp>
#include <TISP_multiplexerSmooth.hpp>
#include <cstdint>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

namespace {
constexpr size_t kScratchAlignBytes = 64U;

/* Copies a dense or pitched 2D region of elements; the pitches are in elements. */
template <typename T>
void copy2D(T *pDst, size_t dstPitch, const T *pSrc, size_t srcPitch, size_t rows, size_t cols) noexcept
{
   for (size_t r = 0U; r < rows; r++) {
      for (size_t c = 0U; c < cols; c++) {
         pDst[(r * dstPitch) + c] = pSrc[(r * srcPitch) + c]; // NOLINT(MISRA.PTR.ARITH)
      }
   }
}

size_t alignUp(size_t bytes) noexcept { return (bytes + kScratchAlignBytes - 1U) & ~(kScratchAlignBytes - 1U); }
} // namespace

template <typename T>
size_t MultiplexerSmooth<T>::calcSmoothedSamples(size_t numSamples, size_t sampleRate, float fadeTime) noexcept
{
   const size_t smoothed = static_cast<size_t>(sampleRate * fadeTime / 1000);
   return (smoothed > numSamples) ? numSamples : smoothed;
}

template <typename T>
size_t MultiplexerSmooth<T>::calcScratchBytes(size_t numChannels,
                                              size_t numSamples,
                                              size_t sampleRate,
                                              float  fadeTime) noexcept
{
   const size_t smoothed = calcSmoothedSamples(numSamples, sampleRate, fadeTime);
   return 3U * alignUp(numChannels * smoothed * sizeof(T));
}

//! [TISP::MultiplexerSmooth constructor]

template <typename T>
MultiplexerSmooth<T>::MultiplexerSmooth(const TISP_BufDescList *pInputs,
                                        const TISP_BufDescList *pOutputs,
                                        void                   *pScratch,
                                        size_t                  scratchBytes,
                                        const T                *pGainFadeIn,
                                        const T                *pGainFadeOut,
                                        const MultiplexerSmoothTunableParams<T> *pDefaultTunableParams,
                                        size_t                  sampleRate,
                                        float                   fadeTime,
                                        const char             *nodeName,
                                        uint32_t                nodeId,
                                        ErrorCtxt              &errorCtx)
    : _numInputs(0U), _in{}, _out{}, _pY(nullptr), _pGainFadeIn(nullptr), _pGainFadeOut(nullptr), _pHistory(nullptr),
      _pWsIn(nullptr), _pWsOut(nullptr), _width(0U), _height(0U), _inPitch(0U), _outPitch(0U), _blkRows(0U),
      _blkCols(0U), _smoothedSamples(0U), _curentIdx(0U), _prevIdx(0U), _isInterleave(false), _directFade(false)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   size_t numSamples  = 0U;
   size_t numChannels = 0U;

   if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("MultiplexerSmooth constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else if (pGainFadeIn == nullptr) {
      errorCtx.setNullPointerError("MultiplexerSmooth constructor", "gain pointer pGainFadeIn is null");
   }
   else if (pGainFadeOut == nullptr) {
      errorCtx.setNullPointerError("MultiplexerSmooth constructor", "gain pointer pGainFadeOut is null");
   }
   else if (sampleRate == 0U) {
      errorCtx.setInvalidParameterError("MultiplexerSmooth constructor", "sampleRate must be greater than zero");
   }
   else if (fadeTime < 0) {
      errorCtx.setInvalidParameterError("MultiplexerSmooth constructor", "fadeTime must not be negative");
   }
   else {
      _pGainFadeIn  = pGainFadeIn;
      _pGainFadeOut = pGainFadeOut;
   }

   // Buffer checks (skipped once an error is set): 1..kMaxSrcAddr inputs and one output
   if (TISP_checkBufDescList<T>(pInputs, 1U, static_cast<size_t>(kMaxSrcAddr), "MultiplexerSmooth constructor (inputs)",
                                errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "MultiplexerSmooth constructor (outputs)", errorCtx)) {
      _numInputs    = pInputs->numBufs;
      _out          = pOutputs->pDesc[0];
      _isInterleave = (_out.isInterleave == 1U);
      _width        = _out.width;
      _height       = _out.height;
      numSamples    = _isInterleave ? _height : _width;
      numChannels   = _isInterleave ? _width : _height;
      _outPitch     = _out.pitchBytes / sizeof(T);
      _inPitch      = pInputs->pDesc[0].pitchBytes / sizeof(T);

      for (size_t i = 0U; (i < _numInputs) && errorCtx.isSuccess(); i++) {
         const TISP_BufDesc2D &in = pInputs->pDesc[i]; // NOLINT(MISRA.PTR.ARITH)
         if (in.isInterleave != _out.isInterleave) {
            errorCtx.setInvalidParameterError("MultiplexerSmooth constructor", "input and output interleave must match");
         }
         else if ((in.width != _width) || (in.height != _height)) {
            errorCtx.setInvalidParameterError("MultiplexerSmooth constructor",
                                              "every input must have the output width and height");
         }
         else if (in.pitchBytes != pInputs->pDesc[0].pitchBytes) {
            errorCtx.setInvalidParameterError("MultiplexerSmooth constructor", "every input must have the same pitch");
         }
         else {
            _in[i] = in;
         }
      }

      if (errorCtx.isSuccess()) {
         _smoothedSamples = calcSmoothedSamples(numSamples, sampleRate, fadeTime);
         const size_t needBytes = calcScratchBytes(numChannels, numSamples, sampleRate, fadeTime);

         if ((needBytes != 0U) && (pScratch == nullptr)) {
            errorCtx.setNullPointerError("MultiplexerSmooth constructor", "scratch pointer pScratch is null");
         }
         else if (scratchBytes < needBytes) {
            errorCtx.setInvalidParameterError("MultiplexerSmooth constructor",
                                              "scratchBytes is smaller than calcScratchBytes()");
         }
         else {
            _pY        = static_cast<T *>(_out.pBuf);
            _curentIdx = (pDefaultTunableParams->srcIndex >= _numInputs) ? 0U : pDefaultTunableParams->srcIndex;
            _prevIdx   = _curentIdx;
            _blkRows   = _isInterleave ? _smoothedSamples : _height;
            _blkCols   = _isInterleave ? _width : _smoothedSamples;

            if (_smoothedSamples != 0U) {
               const size_t blockBytes = needBytes / 3U;
               uint8_t     *pBase      = static_cast<uint8_t *>(pScratch);
               _pHistory               = reinterpret_cast<T *>(pBase);                  // NOLINT(MISRA.PTR.ARITH)
               _pWsIn                  = reinterpret_cast<T *>(pBase + blockBytes);     // NOLINT(MISRA.PTR.ARITH)
               _pWsOut                 = reinterpret_cast<T *>(pBase + (2U * blockBytes)); // NOLINT(MISRA.PTR.ARITH)
            }

            // The whole frame is faded in place only when input and output are already dense
            _directFade = (_smoothedSamples == numSamples) && (_inPitch == _blkCols) && (_outPitch == _blkCols);
         }
      }
   }

   (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                   "numInputs=%zu,widthIn=%zu,heightIn=%zu,isInterleave=%u,smoothedSamples=%zu", _numInputs, _width,
                   _height, static_cast<uint32_t>(_isInterleave), _smoothedSamples);

   if (errorCtx.isSuccess()) {
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /***********************************************************************/
      /* Initialize data structures required by DSPLIB_blkCopy2D             */
      /***********************************************************************/
      DSPLIB_blkCopy2DInitArgs kerInitArgsD;
      kerInitArgsD.funcStyle = DSPLIB_FUNCTION_OPTIMIZED;

      _handleBlkCopy = make_unique_handle<char>(DSPLIB_blkCopy2D_getHandleSize(&kerInitArgsD));
      if (!_handleBlkCopy) {
         errorCtx.setMemoryError("MultiplexerSmooth constructor", "failed to allocate blkCopy2D handle");
      }

      if (errorCtx.isSuccess()) {
         DSPLIB_bufParams2D_t bufParamsIn0D;
         DSPLIB_bufParams2D_t bufParamsOutD;

         bufParamsIn0D.data_type = DSPLIB::DSPLIB_element_dType<T>::value;
         bufParamsIn0D.dim_x     = static_cast<uint32_t>(_width);
         bufParamsIn0D.dim_y     = static_cast<uint32_t>(_height);
         bufParamsIn0D.stride_y  = static_cast<int32_t>(_in[0].pitchBytes);

         bufParamsOutD.data_type = DSPLIB::DSPLIB_element_dType<T>::value;
         bufParamsOutD.dim_x     = static_cast<uint32_t>(_width);
         bufParamsOutD.dim_y     = static_cast<uint32_t>(_height);
         bufParamsOutD.stride_y  = static_cast<int32_t>(_out.pitchBytes);

         DSPLIB_STATUS checkRetD =
             DSPLIB_blkCopy2D_init_checkParams(_handleBlkCopy.get(), &bufParamsIn0D, &bufParamsOutD, &kerInitArgsD);
         if (errorCtx.remapXLIBError(checkRetD, "DSPLIB_blkCopy2D_init_checkParams")) {
            DSPLIB_STATUS initRetD =
                DSPLIB_blkCopy2D_init(_handleBlkCopy.get(), &bufParamsIn0D, &bufParamsOutD, &kerInitArgsD);
            (void) errorCtx.remapXLIBError(initRetD, "DSPLIB_blkCopy2D_init");
         }
      }

      /***********************************************************************/
      /* Initialize data structures required by AUDIOLIB_crossfade           */
      /***********************************************************************/
      if (errorCtx.isSuccess() && (_smoothedSamples != 0U)) {
         AUDIOLIB_crossfade_InitArgs kerInitArgs;
         kerInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
         kerInitArgs.isInterleave = _isInterleave ? 1U : 0U;

         _handleCrossFader = make_unique_handle<char>(AUDIOLIB_crossfade_getHandleSize(&kerInitArgs));
         if (!_handleCrossFader) {
            errorCtx.setMemoryError("MultiplexerSmooth constructor", "failed to allocate crossfade handle");
         }

         if (errorCtx.isSuccess()) {
            // The history and the workspaces are dense; the output is dense unless the frame is faded in place
            const int32_t densePitch = static_cast<int32_t>(_blkCols * sizeof(T));

            AUDIOLIB_bufParams2D_t bufParamsCrosFadeIn0;
            AUDIOLIB_bufParams2D_t bufParamsCrosFadeIn1;
            AUDIOLIB_bufParams2D_t bufParamsCrosFadeOut;
            AUDIOLIB_bufParams1D_t bufParamsCrosFadeGain0;
            AUDIOLIB_bufParams1D_t bufParamsCrosFadeGain1;

            bufParamsCrosFadeIn0.data_type = AUDIOLIB_element_dType<T>::value;
            bufParamsCrosFadeIn0.dim_x     = static_cast<uint32_t>(_blkCols);
            bufParamsCrosFadeIn0.dim_y     = static_cast<uint32_t>(_blkRows);
            bufParamsCrosFadeIn0.stride_y  = densePitch;

            bufParamsCrosFadeIn1 = bufParamsCrosFadeIn0;
            bufParamsCrosFadeOut = bufParamsCrosFadeIn0;

            bufParamsCrosFadeGain0.data_type = AUDIOLIB_element_dType<T>::value;
            bufParamsCrosFadeGain0.dim_x     = static_cast<uint32_t>(_smoothedSamples);
            bufParamsCrosFadeGain1           = bufParamsCrosFadeGain0;

            AUDIOLIB_STATUS checkRet = AUDIOLIB_crossfade_init_checkParams(
                _handleCrossFader.get(), &bufParamsCrosFadeIn0, &bufParamsCrosFadeIn1, &bufParamsCrosFadeGain0,
                &bufParamsCrosFadeGain1, &bufParamsCrosFadeOut, &kerInitArgs);
            if (errorCtx.remapXLIBError(checkRet, "AUDIOLIB_crossfade_init_checkParams")) {
               AUDIOLIB_STATUS initRet = AUDIOLIB_crossfade_init(
                   _handleCrossFader.get(), &bufParamsCrosFadeIn0, &bufParamsCrosFadeIn1, &bufParamsCrosFadeGain0,
                   &bufParamsCrosFadeGain1, &bufParamsCrosFadeOut, &kerInitArgs);
               (void) errorCtx.remapXLIBError(initRet, "AUDIOLIB_crossfade_init");
            }
         }

         if (errorCtx.isSuccess()) {
            cleanInternalBuffers();
         }
      }
   }
}

//! [TISP::MultiplexerSmooth setParams]
template <typename T>
bool MultiplexerSmooth<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("MultiplexerSmooth::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<MultiplexerSmoothParamId>(paramId)) {
      case MultiplexerSmoothParamId::kSrcIndex: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("MultiplexerSmooth::setParams",
                                              "Value size smaller than expected for kSrcIndex");
         }
         else {
            uint32_t paramValue = 0;
            memcpy(&paramValue, value, sizeof(uint32_t));
            if (paramValue < _numInputs) {
               _curentIdx = paramValue;
            }
            else {
               errorCtx.setInvalidParameterError("MultiplexerSmooth::setParams", "srcIndex out of bounds");
            }
         }
         break;
      }
      case MultiplexerSmoothParamId::kAll: {
         const MultiplexerSmoothTunableParams<T> *pParams = static_cast<const MultiplexerSmoothTunableParams<T> *>(value);
         if (size < sizeof(MultiplexerSmoothTunableParams<T>)) {
            errorCtx.setInvalidParameterError("MultiplexerSmooth::setParams", "Value size smaller than expected for kAll");
         }
         else if (pParams->srcIndex >= _numInputs) {
            errorCtx.setInvalidParameterError("MultiplexerSmooth::setParams", "srcIndex out of bounds");
         }
         else {
            _curentIdx = pParams->srcIndex;
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("MultiplexerSmooth::setParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool MultiplexerSmooth<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("MultiplexerSmooth::getParams", "value pointer is null");
   }
   else if (size == nullptr) {
      errorCtx.setNullPointerError("MultiplexerSmooth::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<MultiplexerSmoothParamId>(paramId)) {
      case MultiplexerSmoothParamId::kSrcIndex: {
         if (*size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("MultiplexerSmooth::getParams", "Provided buffer size is too small");
         }
         else {
            uint32_t paramValue = static_cast<uint32_t>(_curentIdx);
            memcpy(value, &paramValue, sizeof(uint32_t));
         }
         *size = sizeof(uint32_t);
         break;
      }
      case MultiplexerSmoothParamId::kAll: {
         if (*size < sizeof(MultiplexerSmoothTunableParams<T>)) {
            errorCtx.setInvalidParameterError("MultiplexerSmooth::getParams", "Provided buffer size is too small");
         }
         else {
            MultiplexerSmoothTunableParams<T> *pParams = static_cast<MultiplexerSmoothTunableParams<T> *>(value);
            pParams->srcIndex = static_cast<uint32_t>(_curentIdx);
         }
         *size = sizeof(MultiplexerSmoothTunableParams<T>);
         break;
      }
      default:
         errorCtx.setInvalidParameterError("MultiplexerSmooth::getParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T> void *MultiplexerSmooth<T>::getInputAddr(size_t index) const noexcept
{
   void *result = nullptr;
   if (index < _numInputs) {
      result = _in[index].pBuf;
   }
   return result;
}

template <typename T> void *MultiplexerSmooth<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? static_cast<void *>(_pY) : nullptr;
}

template <typename T> size_t MultiplexerSmooth<T>::getNumInputs() const noexcept { return _numInputs; }

template <typename T> size_t MultiplexerSmooth<T>::getNumOutputs() const noexcept { return 1; }

//! [TISP::MultiplexerSmooth setAddr]
template <typename T> void MultiplexerSmooth<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      for (size_t i = 0U; i < _numInputs; i++) {
         _in[i].pBuf = addr.src[i];
      }
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addr.dst[0];
      _pY       = static_cast<T *>(addr.dst[0]);
   }
}

template <typename T> void MultiplexerSmooth<T>::exec() noexcept
{
   const T *pX = static_cast<const T *>(_in[_curentIdx].pBuf);

   if ((_prevIdx == _curentIdx) || (_smoothedSamples == 0U)) {
      /* If the source index is not changed, just do a block copy */
      DSPLIB_blkCopy2D_exec(_handleBlkCopy.get(), const_cast<T *>(pX), _pY);
   }
   else {
      /* Update the _prevIdx with _curentIdx */
      _prevIdx = _curentIdx;

      if (_directFade) {
         /* Full dense frame to be faded */
         AUDIOLIB_crossfade_exec(_handleCrossFader.get(), _pHistory, const_cast<T *>(pX),
                                 const_cast<T *>(_pGainFadeOut), const_cast<T *>(_pGainFadeIn), _pY);
      }
      else {
         /* Fade the leading _smoothedSamples samples in the dense workspaces */
         copy2D(_pWsIn, _blkCols, pX, _inPitch, _blkRows, _blkCols);
         AUDIOLIB_crossfade_exec(_handleCrossFader.get(), _pHistory, _pWsIn, const_cast<T *>(_pGainFadeOut),
                                 const_cast<T *>(_pGainFadeIn), _pWsOut);
         copy2D(_pY, _outPitch, static_cast<const T *>(_pWsOut), _blkCols, _blkRows, _blkCols);

         /* Copy the samples that are not faded straight to the output */
         if (_isInterleave) {
            copy2D(&_pY[_smoothedSamples * _outPitch], _outPitch, &pX[_smoothedSamples * _inPitch], _inPitch,
                   _height - _smoothedSamples, _width); // NOLINT(MISRA.PTR.ARITH)
         }
         else {
            copy2D(&_pY[_smoothedSamples], _outPitch, &pX[_smoothedSamples], _inPitch, _height,
                   _width - _smoothedSamples); // NOLINT(MISRA.PTR.ARITH)
         }
      }
   }

   /* Update the smoothing history buffer */
   if (_smoothedSamples != 0U) {
      copy2D(_pHistory, _blkCols, pX, _inPitch, _blkRows, _blkCols);
   }
}

template <typename T> void MultiplexerSmooth<T>::cleanInternalBuffers() noexcept
{
   if ((_pHistory != nullptr) && (_smoothedSamples > 0U)) {
      /* The history is stored densely: _smoothedSamples rows of _width elements when interleaved,
       * _height rows of _smoothedSamples elements otherwise. */
      std::memset(_pHistory, 0, _blkRows * _blkCols * sizeof(T));
   }
}

template class MultiplexerSmooth<float>;
template class MultiplexerSmooth<double>;

} // namespace AUDIOLIB
} // namespace TISP
