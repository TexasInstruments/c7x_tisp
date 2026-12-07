// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_delay.hpp>
#include <cmath>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

namespace {
constexpr float kMinSamplingRateHz = 1.0f;
constexpr float kMaxSamplingRateHz = 192000.0f;

double msToSamples(float ms, float samplingRate) noexcept
{
   return std::floor((static_cast<double>(ms) * static_cast<double>(samplingRate)) / 1000.0);
}
} // namespace

//! [TISP::Delay constructor]

template <typename T>
Delay<T>::Delay(const TISP_BufDescList *pInputs,
                const TISP_BufDescList *pOutputs,
                const TISP_BufDescList *pStates,
                void                   *pScratch,
                size_t                  scratchBytes,
                const DelayConfig      *pConfig,
                const char             *nodeName,
                uint32_t                nodeId,
                ErrorCtxt              &errorCtx)
    : _in{}, _out{}, _state{}, _scratch(static_cast<T *>(pScratch)), _mode(0U), _delayMode(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   size_t frameSamples = 0U;
   size_t delaySamples = 0U; // delay in samples, whatever the delayMode

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("Delay constructor", "config pointer pConfig is null");
   }
   else if (pScratch == nullptr) {
      errorCtx.setNullPointerError("Delay constructor", "scratch memory pointer pScratch is null");
   }
   else if (pConfig->mode > 1U) {
      errorCtx.setInvalidParameterError("Delay constructor", "mode must be either zero or one");
   }
   else if (pConfig->delayMode > 2U) {
      errorCtx.setInvalidParameterError("Delay constructor", "delayMode must be zero, one or two");
   }
   else if ((pConfig->delayMode == 2U) && (!(std::isfinite(pConfig->delayMs) && (pConfig->delayMs >= 0.0f)))) {
      errorCtx.setInvalidParameterError("Delay constructor", "delayMs must be finite and non-negative");
   }
   else if ((pConfig->delayMode == 2U) &&
            (!(std::isfinite(pConfig->samplingRate) && (pConfig->samplingRate >= kMinSamplingRateHz) &&
               (pConfig->samplingRate <= kMaxSamplingRateHz)))) {
      errorCtx.setInvalidParameterError("Delay constructor", "samplingRate is out of range");
   }
   else if (pConfig->delayMode == 2U) {
      const double msSamples = msToSamples(pConfig->delayMs, pConfig->samplingRate);
      if (msSamples > static_cast<double>(UINT32_MAX)) {
         errorCtx.setInvalidParameterError("Delay constructor", "delayMs in samples is too large");
      }
      else {
         delaySamples = static_cast<size_t>(msSamples);
      }
   }
   else {
      delaySamples = pConfig->delaySize;
   }

   // Buffer checks (skipped once an error is set): one input, one output, and one delay line
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "Delay constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "Delay constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, 1U, 1U, "Delay constructor (states)", errorCtx)) {
      _in    = pInputs->pDesc[0];
      _out   = pOutputs->pDesc[0];
      _state = pStates->pDesc[0];

      // Samples per channel in one frame; channels are columns when interleaved, rows otherwise
      frameSamples = (_in.isInterleave == 1U) ? _in.height : _in.width;

      // Delay line must hold the delay (linear, mode 0) or the delay + one frame (circular, mode 1), in samples
      if (pConfig->delayMode == 1U) {
         delaySamples = pConfig->delaySize * frameSamples;
      }
      const size_t minWidthD = (pConfig->mode == 1U) ? (delaySamples + frameSamples) : delaySamples;

      if (_in.isInterleave != _out.isInterleave) {
         errorCtx.setInvalidParameterError("Delay constructor", "input and output interleave must match");
      }
      else if ((_in.width != _out.width) || (_in.height != _out.height)) {
         errorCtx.setInvalidParameterError("Delay constructor", "input and output dimensions must match");
      }
      else if (scratchBytes < (_in.width * _in.height * sizeof(T))) {
         errorCtx.setInvalidParameterError("Delay constructor", "scratchBytes is smaller than channels x samples");
      }
      else if (_state.width < minWidthD) {
         errorCtx.setInvalidParameterError("Delay constructor", "delay state width is smaller than the delay requires");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      _mode      = pConfig->mode;
      _delayMode = pConfig->delayMode;

      // Initialize _params and bufParams with the node parameters. The delay line and scratch are owned state,
      // not exposed via getInputAddr(), so only the primary data buffers are represented here.
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "width=%zu,height=%zu,delaySamples=%zu",
                      _in.width, _in.height, delaySamples);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      AUDIOLIB_delay_InitArgs kerInitArgs;
      kerInitArgs.funcStyle  = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.interleave = _in.isInterleave;
      kerInitArgs.mode       = _mode;
      kerInitArgs.delaySize  = delaySamples;

      _handle = make_unique_handle<char>(AUDIOLIB_delay_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("Delay constructor", "failed to allocate delay handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn    = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsDelay = TISP_toAudiolibBufParams2D<T>(_state);
         AUDIOLIB_bufParams2D_t bufParamsOut   = TISP_toAudiolibBufParams2D<T>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/

         AUDIOLIB_STATUS status =
             AUDIOLIB_delay_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsDelay, &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from AUDIOLIB to for delay to set SE/SA params             */
         /******************************************************************************/

         if (errorCtx.remapXLIBError(status, "AUDIOLIB_delay_init_checkParams")) {
            status = AUDIOLIB_delay_init(_handle.get(), &bufParamsIn, &bufParamsDelay, &bufParamsOut, &kerInitArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_delay_init")) {
               cleanInternalBuffers();
            }
         }
      }
   }
}

template <typename T> void *Delay<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> void *Delay<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t Delay<T>::getNumInputs() const noexcept { return 1; }

template <typename T> size_t Delay<T>::getNumOutputs() const noexcept { return 1; }

//! [TISP::Delay setAddr]
template <typename T> void Delay<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if (mode == kAddrModeIn) {
      _in.pBuf = addr.src[0];
   }
   if (mode == kAddrModeOut) {
      _out.pBuf = addr.dst[0];
   }

   if (mode == kAddrModeInOut) {
      _in.pBuf  = addr.src[0];
      _out.pBuf = addr.dst[0];
   }
}

template <typename T> void Delay<T>::exec() noexcept
{
   AUDIOLIB_delay_exec(_handle.get(), _in.pBuf, _state.pBuf, _out.pBuf, _scratch);
}

template <typename T> void Delay<T>::cleanInternalBuffers() noexcept
{
   if (_state.pBuf != nullptr && _state.height > 0) {
      if (_mode == 0U) {
         /* Linear delay: the kernel only ever indexes the first _state.width elements of a
          * row, so the remainder of the row up to the state pitch is padding it never touches. */
         for (size_t row = 0; row < _state.height; row++) {
            uint8_t *pRow = static_cast<uint8_t *>(_state.pBuf) + (row * _state.pitchBytes); // NOLINT(MISRA.PTR.ARITH)
            std::memset(pRow, 0, _state.width * sizeof(T));
         }
      }
      else {
         /* Circular delay: AUDIOLIB_delay_init derives delayBuffSize from stride_y, so readIdx and
          * writeIdx wrap over the whole state pitch. The entire row is live circular buffer - clearing
          * only the state width would leave stale samples that readIdx walks into. */
         std::memset(_state.pBuf, 0, _state.height * _state.pitchBytes);
      }
   }
}

template class Delay<float>;
template class Delay<double>;

} // namespace AUDIOLIB
} // namespace TISP
