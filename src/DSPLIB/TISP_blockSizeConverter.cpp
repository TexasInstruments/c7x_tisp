// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_DSPLIB_common.hpp"
#include <TISP_blockSizeConverter.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace DSPLIB {

template <typename T>
BlockSizeConverter<T>::BlockSizeConverter(const TISP_BufDescList         *pInputs,
                                          const TISP_BufDescList         *pOutputs,
                                          const TISP_BufDescList         *pStates,
                                          const BlockSizeConverterConfig *pConfig,
                                          const char                     *nodeName,
                                          uint32_t                        nodeId,
                                          ErrorCtxt                      &errorCtx)
    : _in{}, _out{}, _state{}, _config{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("BlockSizeConverter constructor", "build params pointer pConfig is null");
   }
   else {
      _config = *pConfig;
   }

   size_t   inBlockSize  = 0U;
   uint64_t outBlockSize = 0U;

   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "BlockSizeConverter constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "BlockSizeConverter constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, 1U, 1U, "BlockSizeConverter constructor (states)", errorCtx)) {
      _in    = pInputs->pDesc[0];
      _out   = pOutputs->pDesc[0];
      _state = pStates->pDesc[0];

      // -k is k times the input block size, the kernel takes only the actual size
      const int64_t  configSize    = _config.outBlockSize;
      const uint64_t absConfigSize = static_cast<uint64_t>((configSize < 0) ? -configSize : configSize);
      inBlockSize                  = (_in.isInterleave == 1U) ? _in.height : _in.width;
      outBlockSize                 = (configSize < 0) ? (absConfigSize * inBlockSize) : absConfigSize;

      if (_in.isInterleave > 1U) {
         errorCtx.setInvalidParameterError("BlockSizeConverter constructor", "isInterleave must be either zero or one");
      }
      else if (_out.isInterleave != _in.isInterleave) {
         errorCtx.setInvalidParameterError("BlockSizeConverter constructor", "output 0 layout must match input 0");
      }
      // The kernel takes 32-bit sizes, so a wider value would wrap instead of failing its checks
      else if ((inBlockSize > UINT32_MAX) || (outBlockSize < inBlockSize) || (outBlockSize > UINT32_MAX)) {
         errorCtx.setInvalidParameterError("BlockSizeConverter constructor",
                                           "outBlockSize must be from the input block size to UINT32_MAX");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "width=%zu,height=%zu,isInterleave=%u",
                      _in.width, _in.height, static_cast<uint32_t>(_in.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      DSPLIB_blockSizeConverter_InitArgs kerInitArgs;
      kerInitArgs.funcStyle    = DSPLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.isInterleave = _in.isInterleave;
      kerInitArgs.numChannels  = static_cast<uint32_t>((_in.isInterleave == 1U) ? _in.width : _in.height);
      kerInitArgs.inBlockSize  = static_cast<uint32_t>(inBlockSize);
      kerInitArgs.outBlockSize = static_cast<uint32_t>(outBlockSize);

      _handle = make_unique_handle<char>(DSPLIB_blockSizeConverter_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("BlockSizeConverter constructor", "failed to allocate blockSizeConverter handle");
      }
      else {
         DSPLIB_bufParams2D_t bufParamsIn    = TISP_toDsplibBufParams2D<T>(_in);
         DSPLIB_bufParams2D_t bufParamsOut   = TISP_toDsplibBufParams2D<T>(_out);
         DSPLIB_bufParams2D_t bufParamsState = {};
         uint32_t             stateAlign     = 0U;

         DSPLIB_STATUS status = DSPLIB_blockSizeConverter_getStateBufferDesc(
             bufParamsIn.data_type, kerInitArgs.isInterleave, kerInitArgs.numChannels, kerInitArgs.inBlockSize,
             kerInitArgs.outBlockSize, &bufParamsState, &stateAlign);
         if (errorCtx.remapXLIBError(status, "DSPLIB_blockSizeConverter_getStateBufferDesc")) {
            const size_t rowBytes   = _state.width * sizeof(T);
            const size_t stateRows  = bufParamsState.dim_y;
            const size_t stateBytes = stateRows * static_cast<size_t>(bufParamsState.stride_y);

            // Packed rows only: the kernel uses the whole buffer and the reset clears width elements per row
            if ((_state.pitchBytes != rowBytes) || ((_state.height * rowBytes) < stateBytes)) {
               errorCtx.setInvalidParameterError("BlockSizeConverter constructor",
                                                 "state buffer is padded or too small");
            }
            else {
               status = DSPLIB_blockSizeConverter_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsState,
                                                                   &bufParamsOut, &kerInitArgs);
               if (errorCtx.remapXLIBError(status, "DSPLIB_blockSizeConverter_init_checkParams")) {
                  status = DSPLIB_blockSizeConverter_init(_handle.get(), &bufParamsIn, &bufParamsState, &bufParamsOut,
                                                          &kerInitArgs);
                  errorCtx.remapXLIBError(status, "DSPLIB_blockSizeConverter_init");
               }
            }
         }

         if (errorCtx.isSuccess()) {
            // Rejects a circular state that is not aligned to its own size
            status = DSPLIB_blockSizeConverter_exec_checkParams(_handle.get(), _in.pBuf, _state.pBuf, _out.pBuf);
            if (errorCtx.remapXLIBError(status, "DSPLIB_blockSizeConverter_exec_checkParams")) {
               cleanInternalBuffers();
            }
         }
      }
   }
}

template <typename T> void *BlockSizeConverter<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t BlockSizeConverter<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *BlockSizeConverter<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t BlockSizeConverter<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void BlockSizeConverter<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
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

template <typename T> void BlockSizeConverter<T>::exec() noexcept
{
   DSPLIB_blockSizeConverter_exec(_handle.get(), _in.pBuf, _state.pBuf, _out.pBuf);
}

template <typename T> void BlockSizeConverter<T>::cleanInternalBuffers() noexcept
{
   if (_state.pBuf != nullptr) {
      for (size_t row = 0U; row < _state.height; row++) {
         (void) memset(static_cast<char *>(_state.pBuf) + (row * _state.pitchBytes), 0, _state.width * sizeof(T));
      }
   }
}

template class BlockSizeConverter<int16_t>;
template class BlockSizeConverter<int32_t>;
template class BlockSizeConverter<float>;
template class BlockSizeConverter<double>;
template class BlockSizeConverter<int8_t>;
template class BlockSizeConverter<uint8_t>;
template class BlockSizeConverter<uint16_t>;
template class BlockSizeConverter<uint32_t>;
template class BlockSizeConverter<int64_t>;
template class BlockSizeConverter<uint64_t>;

} // namespace DSPLIB
} // namespace TISP
