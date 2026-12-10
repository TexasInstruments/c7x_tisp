// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_DSPLIB_common.hpp"
#include <TISP_sampleAndHold.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace DSPLIB {

template <typename T, typename T1>
SampleAndHold<T, T1>::SampleAndHold(const TISP_BufDescList *pInputs,
                                    const TISP_BufDescList *pOutputs,
                                    void                   *pScratch,
                                    size_t                  scratchBytes,
                                    const char             *nodeName,
                                    uint32_t                nodeId,
                                    ErrorCtxt              &errorCtx)
    : _in{}, _inputs{}, _out{}, _scratch(nullptr), _scratchBytes(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pInputs == nullptr) {
      errorCtx.setNullPointerError("SampleAndHold constructor (inputs)", "buffer descriptor list is null");
   }
   else if (pInputs->numBufs != 2U) {
      errorCtx.setInvalidParameterError("SampleAndHold constructor (inputs)", "unexpected number of buffers");
   }
   else {
      // Input 0 is the signal (type T), input 1 the trigger (type T1)
      const TISP_BufDescList sigList = {pInputs->pDesc, 1U};
      if (TISP_checkBufDescList<T>(&sigList, 1U, 1U, "SampleAndHold constructor (inputs)", errorCtx)) {
         const TISP_BufDescList trigList = {&pInputs->pDesc[1], 1U}; // NOLINT(MISRA.PTR.ARITH)
         TISP_checkBufDescList<T1>(&trigList, 1U, 1U, "SampleAndHold constructor (trigger input)", errorCtx);
      }
   }

   if (errorCtx.isSuccess() &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "SampleAndHold constructor (outputs)", errorCtx)) {
      for (size_t i = 0U; i < 2U; i++) {
         _in[i]     = pInputs->pDesc[i]; // NOLINT(MISRA.PTR.ARITH)
         _inputs[i] = _in[i].pBuf;
      }
      _out          = pOutputs->pDesc[0];
      _scratch      = pScratch;
      _scratchBytes = scratchBytes;

      size_t expectedSize =
          calcScratchSize(_in[0].isInterleave, _in[0].height, _in[0].width, _in[1].height, _in[1].width);

      if (_in[1].isInterleave != _in[0].isInterleave) {
         errorCtx.setInvalidParameterError("SampleAndHold constructor", "input 1 layout must match input 0");
      }
      else if (_out.isInterleave != _in[0].isInterleave) {
         errorCtx.setInvalidParameterError("SampleAndHold constructor", "output 0 layout must match input 0");
      }
      else if ((expectedSize > 0U) && (pScratch == nullptr)) {
         errorCtx.setNullPointerError("SampleAndHold constructor", "scratch pointer pScratch is null");
      }
      else if (scratchBytes < expectedSize) {
         errorCtx.setInvalidParameterError("SampleAndHold constructor", "scratchBytes is smaller than calcScratchSize");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,height=%zu,trigWidth=%zu,trigHeight=%zu,isInterleave=%u", _in[0].width, _in[0].height,
                      _in[1].width, _in[1].height, static_cast<uint32_t>(_in[0].isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      DSPLIB_sampleAndHold_InitArgs kerInitArgs;
      kerInitArgs.funcStyle    = DSPLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.isInterleave = _in[0].isInterleave;
      kerInitArgs.numChannels  = static_cast<uint32_t>((_in[0].isInterleave == 1U) ? _in[0].width : _in[0].height);

      _handle = make_unique_handle<char>(DSPLIB_sampleAndHold_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("SampleAndHold constructor", "failed to allocate sampleAndHold handle");
      }
      else {
         DSPLIB_bufParams2D_t bufParamsIn   = TISP_toDsplibBufParams2D<T>(_in[0]);
         DSPLIB_bufParams2D_t bufParamsTrig = TISP_toDsplibBufParams2D<T1>(_in[1]);
         DSPLIB_bufParams2D_t bufParamsOut  = TISP_toDsplibBufParams2D<T>(_out);
         DSPLIB_STATUS status = DSPLIB_sampleAndHold_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsTrig,
                                                                      &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "DSPLIB_sampleAndHold_init_checkParams")) {
            status =
                DSPLIB_sampleAndHold_init(_handle.get(), &bufParamsIn, &bufParamsTrig, &bufParamsOut, &kerInitArgs);
            errorCtx.remapXLIBError(status, "DSPLIB_sampleAndHold_init");
         }
      }
   }
}

template <typename T, typename T1>
size_t SampleAndHold<T, T1>::calcScratchSize(uint8_t isInterleave,
                                             size_t  numChannels,
                                             size_t  numSamples,
                                             size_t  trigChannels,
                                             size_t  trigSamples) noexcept
{
   constexpr size_t lanes        = __C7X_VEC_SIZE_BYTES__ / sizeof(T);
   size_t           scratchBytes = 0U;

   if ((isInterleave == 0U) && (trigSamples > 1U) && (numChannels > 1U)) {
      size_t scratchRows = (((numSamples + lanes - 1U) / lanes) * lanes) + ((trigChannels > 1U) ? numSamples : 0U);
      scratchBytes       = scratchRows * (((numChannels + lanes - 1U) / lanes) * lanes) * sizeof(T);
   }

   return scratchBytes;
}

template <typename T, typename T1> void *SampleAndHold<T, T1>::getInputAddr(size_t index) const noexcept
{
   return (index < 2U) ? _inputs[index] : nullptr;
}

template <typename T, typename T1> size_t SampleAndHold<T, T1>::getNumInputs() const noexcept { return 2U; }

template <typename T, typename T1> void *SampleAndHold<T, T1>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _out.pBuf : nullptr;
}

template <typename T, typename T1> size_t SampleAndHold<T, T1>::getNumOutputs() const noexcept { return 1U; }

template <typename T, typename T1> void SampleAndHold<T, T1>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if (mode == kAddrModeIn) {
      for (size_t i = 0U; i < 2U; i++) {
         _in[i].pBuf = addr.src[i];
         _inputs[i]  = addr.src[i];
      }
   }
   if (mode == kAddrModeOut) {
      _out.pBuf = addr.dst[0];
   }

   if (mode == kAddrModeInOut) {
      for (size_t i = 0U; i < 2U; i++) {
         _in[i].pBuf = addr.src[i];
         _inputs[i]  = addr.src[i];
      }
      _out.pBuf = addr.dst[0];
   }
}

template <typename T, typename T1> void SampleAndHold<T, T1>::exec() noexcept
{
   DSPLIB_sampleAndHold_exec(_handle.get(), _in[0].pBuf, _in[1].pBuf, _out.pBuf, _scratch);
}

template class SampleAndHold<int8_t, int8_t>;
template class SampleAndHold<int8_t, uint8_t>;
template class SampleAndHold<uint8_t, int8_t>;
template class SampleAndHold<uint8_t, uint8_t>;
template class SampleAndHold<int16_t, int16_t>;
template class SampleAndHold<int16_t, uint16_t>;
template class SampleAndHold<uint16_t, int16_t>;
template class SampleAndHold<uint16_t, uint16_t>;
template class SampleAndHold<int32_t, int32_t>;
template class SampleAndHold<int32_t, uint32_t>;
template class SampleAndHold<uint32_t, int32_t>;
template class SampleAndHold<uint32_t, uint32_t>;
template class SampleAndHold<int64_t, int64_t>;
template class SampleAndHold<int64_t, uint64_t>;
template class SampleAndHold<uint64_t, int64_t>;
template class SampleAndHold<uint64_t, uint64_t>;
template class SampleAndHold<float, int32_t>;
template class SampleAndHold<float, uint32_t>;
template class SampleAndHold<double, int64_t>;
template class SampleAndHold<double, uint64_t>;

} // namespace DSPLIB
} // namespace TISP
