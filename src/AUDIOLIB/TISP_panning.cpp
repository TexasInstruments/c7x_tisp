// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_panning.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

namespace {
/* AUDIOLIB_panning_exec loads the gain buffer a whole vector at a time, so it is allocated to a multiple of
 * this many bytes (one C7x vector on the widest supported core). */
constexpr size_t kPanningGainAlignBytes = 64U;
} // namespace

//! [TISP::Panning constructor]

template <typename T>
Panning<T>::Panning(const TISP_BufDescList        *pInputs,
                    const TISP_BufDescList        *pOutputs,
                    const PanningConfig           *pConfig,
                    const PanningTunableParams<T> *pDefaultTunableParams,
                    const char                    *nodeName,
                    uint32_t                       nodeId,
                    ErrorCtxt                     &errorCtx)
    : _in{}, _out{}, _numChannels(0U), _samplingRate(0), _params{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("Panning constructor", "build params pointer pConfig is null");
   }
   else if (pConfig->pChannelConfig == nullptr) {
      errorCtx.setNullPointerError("Panning constructor", "channel config pointer pConfig->pChannelConfig is null");
   }
   else if (pConfig->samplingRate <= 0) {
      errorCtx.setInvalidParameterError("Panning constructor", "samplingRate must be greater than zero");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("Panning constructor", "default params pointer pDefaultTunableParams is null");
   }
   else {
      (void) checkTunableParams(*pDefaultTunableParams, "Panning constructor", errorCtx);
   }

   // Buffer checks (skipped once an error is set): one mono input, one multichannel output. The checks report
   // through errorCtx, so they are evaluated one after the other rather than as operands of &&.
   bool buffersValid = TISP_checkBufDescList<T>(pInputs, 1U, 1U, "Panning constructor (inputs)", errorCtx);
   if (buffersValid) {
      buffersValid = TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "Panning constructor (outputs)", errorCtx);
   }

   if (buffersValid) {
      _in  = pInputs->pDesc[0];
      _out = pOutputs->pDesc[0];

      /* Sample axis is the width for non-interleaved data and the height for interleaved data. */
      const bool   isInterleave = (_in.isInterleave == 1U);
      const size_t inSamples    = isInterleave ? _in.height : _in.width;
      const size_t outSamples   = isInterleave ? _out.height : _out.width;
      const size_t inChannels   = isInterleave ? _in.width : _in.height;

      if (_in.isInterleave != _out.isInterleave) {
         errorCtx.setInvalidParameterError("Panning constructor", "input and output interleave must match");
      }
      else if (inChannels != 1U) {
         errorCtx.setInvalidParameterError("Panning constructor", "input must be a single (mono) channel");
      }
      else if (inSamples != outSamples) {
         errorCtx.setInvalidParameterError("Panning constructor",
                                           "input and output must have the same number of samples");
      }
      else if ((reinterpret_cast<uintptr_t>(_in.pBuf) <
                reinterpret_cast<uintptr_t>(_out.pBuf) + _out.pitchBytes * _out.height) &&
               (reinterpret_cast<uintptr_t>(_out.pBuf) <
                reinterpret_cast<uintptr_t>(_in.pBuf) + _in.pitchBytes * _in.height)) {
         errorCtx.setInvalidParameterError("Panning constructor", "input and output buffers must not overlap");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // One gain per output channel: channels are columns when interleaved, rows otherwise
      _numChannels  = (_out.isInterleave == 1U) ? _out.width : _out.height;
      _samplingRate = pConfig->samplingRate;

      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu, height=%zu, numChannels=%zu, samplingRate=%d, isInterleave=%u", _out.width,
                      _out.height, _numChannels, _samplingRate, static_cast<uint32_t>(_out.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /*************************************************************************/
      /* Initialize data structures required by AUDIOLIB_panning from AUDIOLIB  */
      /*************************************************************************/
      AUDIOLIB_panning_InitArgs kerInitArgs = {};
      kerInitArgs.funcStyle                 = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.numChannels               = static_cast<int32_t>(_numChannels);
      kerInitArgs.channelConfig             = pConfig->pChannelConfig;
      kerInitArgs.isInterleave              = static_cast<int32_t>(_out.isInterleave);

      const size_t gainBytes =
          ((_numChannels * sizeof(T)) + (kPanningGainAlignBytes - 1U)) & ~(kPanningGainAlignBytes - 1U);

      // The kernel carves its per-channel running gains out of the handle and reads them with vector loads, so the
      // handle must be 64-byte aligned
      const int32_t handleSize = AUDIOLIB_panning_getHandleSize(&kerInitArgs);
      if (handleSize > 0) {
         _handle = handleAllocator().allocate64ByteAligned<char>(static_cast<size_t>(handleSize));
      }
      _gains = handleAllocator().allocate64ByteAligned<char>(gainBytes);

      if ((!_handle) || (!_gains)) {
         errorCtx.setMemoryError("Panning constructor", "failed to allocate panning handle or gain buffer");
      }
      else {
         (void) memset(_gains.get(), 0, gainBytes);

         AUDIOLIB_bufParams2D_t bufParamsIn   = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams2D_t bufParamsOut  = TISP_toAudiolibBufParams2D<T>(_out);
         AUDIOLIB_bufParams1D_t bufParamsGain = {};
         bufParamsGain.data_type              = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);
         bufParamsGain.dim_x                  = static_cast<uint32_t>(_numChannels);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/
         AUDIOLIB_STATUS status = AUDIOLIB_panning_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsGain,
                                                                    &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from AUDIOLIB for panning and compute the target gains  */
         /******************************************************************************/
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_panning_init_checkParams")) {
            status = AUDIOLIB_panning_init(_handle.get(), &bufParamsIn, &bufParamsGain, &bufParamsOut, &kerInitArgs);
            if (errorCtx.remapXLIBError(status, "AUDIOLIB_panning_init")) {
               applyTunableParams(*pDefaultTunableParams, errorCtx);
            }
         }
      }
   }
}

template <typename T>
bool Panning<T>::checkTunableParams(const PanningTunableParams<T> &params,
                                    const char                    *funcName,
                                    ErrorCtxt                     &errorCtx) noexcept
{
   if (!std::isfinite(static_cast<double>(params.sourceAzimuth))) {
      errorCtx.setInvalidParameterError(funcName, "sourceAzimuth must be finite");
   }
   else if ((!std::isfinite(static_cast<double>(params.smoothingTime))) || (params.smoothingTime < 0.0F)) {
      errorCtx.setInvalidParameterError(funcName, "smoothingTime must be finite and non-negative");
   }
   else {
      /* Nothing to do here */
   }

   return errorCtx.isSuccess();
}

template <typename T>
void Panning<T>::applyTunableParams(const PanningTunableParams<T> &params, ErrorCtxt &errorCtx) noexcept
{
   AUDIOLIB_panning_SetArgs setArgs = {};
   setArgs.smoothingTime            = params.smoothingTime;
   setArgs.samplingRate             = _samplingRate;
   setArgs.sourceAzimuth            = params.sourceAzimuth;

   AUDIOLIB_STATUS status = AUDIOLIB_panning_set(_handle.get(), _gains.get(), &setArgs);

   if (errorCtx.remapXLIBError(status, "AUDIOLIB_panning_set")) {
      _params = params;
   }
}

template <typename T> void *Panning<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _in.pBuf : nullptr;
}

template <typename T> size_t Panning<T>::getNumInputs() const noexcept { return 1U; }

template <typename T> void *Panning<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _out.pBuf : nullptr;
}

template <typename T> size_t Panning<T>::getNumOutputs() const noexcept { return 1U; }

template <typename T> void Panning<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void Panning<T>::exec() noexcept
{
   // exec() has no error path: every argument was validated at construction, so the status is not needed here
   (void) AUDIOLIB_panning_exec(_handle.get(), _in.pBuf, _gains.get(), _out.pBuf);
}

template <typename T>
bool Panning<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   PanningTunableParams<T> params = _params;

   if (value == nullptr) {
      errorCtx.setNullPointerError("Panning::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<PanningParamId>(paramId)) {
      case PanningParamId::kSourceAzimuth:
         if (size < sizeof(params.sourceAzimuth)) {
            errorCtx.setInvalidParameterError("Panning::setParams",
                                              "Value size smaller than expected for kSourceAzimuth");
         }
         else {
            (void) memcpy(&params.sourceAzimuth, value, sizeof(params.sourceAzimuth));
         }
         break;
      case PanningParamId::kSmoothingTime:
         if (size < sizeof(params.smoothingTime)) {
            errorCtx.setInvalidParameterError("Panning::setParams",
                                              "Value size smaller than expected for kSmoothingTime");
         }
         else {
            (void) memcpy(&params.smoothingTime, value, sizeof(params.smoothingTime));
         }
         break;
      case PanningParamId::kAll:
         if (size < sizeof(PanningTunableParams<T>)) {
            errorCtx.setInvalidParameterError("Panning::setParams", "Value size smaller than expected for kAll");
         }
         else {
            (void) memcpy(&params, value, sizeof(PanningTunableParams<T>));
         }
         break;
      default:
         errorCtx.setInvalidParameterError("Panning::setParams", "Invalid paramId");
         break;
      }
   }

   // checkTunableParams reports through errorCtx, so it is called on its own rather than as an operand of &&
   if (errorCtx.isSuccess()) {
      if (checkTunableParams(params, "Panning::setParams", errorCtx)) {
         applyTunableParams(params, errorCtx);
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool Panning<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = 0U;
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("Panning::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<PanningParamId>(paramId)) {
      case PanningParamId::kSourceAzimuth:
         expectedSize = sizeof(_params.sourceAzimuth);
         pSrc         = &_params.sourceAzimuth;
         break;
      case PanningParamId::kSmoothingTime:
         expectedSize = sizeof(_params.smoothingTime);
         pSrc         = &_params.smoothingTime;
         break;
      case PanningParamId::kAll:
         expectedSize = sizeof(PanningTunableParams<T>);
         pSrc         = &_params;
         break;
      default:
         errorCtx.setInvalidParameterError("Panning::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("Panning::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("Panning::getParams", "Provided buffer size is too small");
      }
      else {
         if (value != pSrc) {
            (void) memcpy(value, pSrc, expectedSize);
         }
         *size = expectedSize;
      }
   }

   return errorCtx.isSuccess();
}

template class Panning<float>;

} // namespace AUDIOLIB
} // namespace TISP
