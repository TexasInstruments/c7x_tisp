// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_frameStatistics.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

template <typename T>
FrameStatistics<T>::FrameStatistics(const TISP_BufDescList                *pInputs,
                                    const TISP_BufDescList                *pOutputs,
                                    const FrameStatisticsTunableParams<T> *pDefaultTunableParams,
                                    const char                            *nodeName,
                                    uint32_t                               nodeId,
                                    ErrorCtxt                             &errorCtx)
    : _in{}, _out{}, _outIndex{}, _numOutputs(0U), _tunableParams{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("FrameStatistics constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else {
      _tunableParams = *pDefaultTunableParams;
   }

   if (!TISP_checkBufDescList<T>(pInputs, 1U, 1U, "FrameStatistics constructor (inputs)", errorCtx)) {
      /* Nothing to do here: the input check reported the error */
   }
   else if (pOutputs == nullptr) {
      errorCtx.setNullPointerError("FrameStatistics constructor (outputs)", "buffer descriptor list is null");
   }
   else if ((pOutputs->numBufs < 1U) || (pOutputs->numBufs > 2U)) {
      errorCtx.setInvalidParameterError("FrameStatistics constructor (outputs)", "unexpected number of buffers");
   }
   else {
      // Output 0 holds the statistics (type T), the optional output 1 the int32_t channel indices
      const TISP_BufDescList statisticOutputs = {pOutputs->pDesc, 1U};
      if (TISP_checkBufDescList<T>(&statisticOutputs, 1U, 1U, "FrameStatistics constructor (outputs)", errorCtx)) {
         const TISP_BufDescList indexOutputs = {&pOutputs->pDesc[1], pOutputs->numBufs - 1U}; // NOLINT(MISRA.PTR.ARITH)
         TISP_checkBufDescList<int32_t>(&indexOutputs, 0U, 1U, "FrameStatistics constructor (index output)", errorCtx);
      }
   }

   if (errorCtx.isSuccess()) {
      _in         = pInputs->pDesc[0];
      _out        = pOutputs->pDesc[0];
      _numOutputs = pOutputs->numBufs;
      if (_numOutputs == 2U) {
         _outIndex = pOutputs->pDesc[1];
      }

      if (_in.isInterleave != 0U) {
         errorCtx.setInvalidParameterError("FrameStatistics constructor", "input 0 must be planar");
      }
      else if (_out.isInterleave != 0U) {
         errorCtx.setInvalidParameterError("FrameStatistics constructor", "output 0 must be planar");
      }
      // One output value per sample time
      else if ((_out.width != _in.width) || (_out.height != 1U)) {
         errorCtx.setInvalidParameterError("FrameStatistics constructor", "output must be one row of the input width");
      }
      else if ((_numOutputs == 2U) && (_outIndex.isInterleave != 0U)) {
         errorCtx.setInvalidParameterError("FrameStatistics constructor", "output 1 must be planar");
      }
      else if ((_numOutputs == 2U) && ((_outIndex.width != _in.width) || (_outIndex.height != 1U))) {
         errorCtx.setInvalidParameterError("FrameStatistics constructor",
                                           "index output must be one row of the input width");
      }
      else if (_tunableParams.statisticsType > 10U) {
         errorCtx.setInvalidParameterError("FrameStatistics constructor", "statisticsType is out of range");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu,height=%zu,isInterleave=%u,numOutputs=%zu", _in.width, _in.height,
                      static_cast<uint32_t>(_in.isInterleave), _numOutputs);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      AUDIOLIB_frameStatistics_InitArgs kerInitArgs;
      kerInitArgs.funcStyle   = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.outputIndex = (_numOutputs == 2U) ? 1U : 0U;
      kerInitArgs.blockSize   = static_cast<uint32_t>(_in.width);

      _handle = make_unique_handle<char>(AUDIOLIB_frameStatistics_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("FrameStatistics constructor", "failed to allocate frameStatistics handle");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn = TISP_toAudiolibBufParams2D<T>(_in);
         AUDIOLIB_bufParams1D_t bufParamsOut;
         bufParamsOut.data_type = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);
         bufParamsOut.dim_x     = static_cast<uint32_t>(_out.width);

         AUDIOLIB_STATUS status =
             AUDIOLIB_frameStatistics_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_frameStatistics_init_checkParams")) {
            status = AUDIOLIB_frameStatistics_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
         }
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_frameStatistics_init")) {
            AUDIOLIB_frameStatistics_SetArgs kerSetArgs;
            kerSetArgs.statisticsType = _tunableParams.statisticsType;
            status                    = AUDIOLIB_frameStatistics_set(_handle.get(), &kerSetArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_frameStatistics_set");
         }
      }
   }
}

template <typename T> void *FrameStatistics<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t FrameStatistics<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *FrameStatistics<T>::getOutputAddr(size_t index) const noexcept
{
   void *result = nullptr;
   if (index == 0U) {
      result = _out.pBuf;
   }
   else if ((index == 1U) && (_numOutputs == 2U)) {
      result = _outIndex.pBuf;
   }
   else {
      result = nullptr;
   }
   return result;
}

template <typename T> size_t FrameStatistics<T>::getNumOutputs() const noexcept { return _numOutputs; }

template <typename T> void FrameStatistics<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
      if (_numOutputs == 2U) {
         _outIndex.pBuf = addrs.dst[1];
      }
   }
}

template <typename T> void FrameStatistics<T>::exec() noexcept
{
   AUDIOLIB_frameStatistics_exec(_handle.get(), _in.pBuf, _out.pBuf, _outIndex.pBuf);
}

template <typename T>
bool FrameStatistics<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("FrameStatistics::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<FrameStatisticsParamId>(paramId)) {
      case FrameStatisticsParamId::kStatisticsType: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("FrameStatistics::setParams",
                                              "Value size smaller than expected for kStatisticsType");
         }
         else {
            uint32_t statisticsType;
            memcpy(&statisticsType, value, sizeof(uint32_t));
            if (statisticsType > 10U) {
               errorCtx.setInvalidParameterError("FrameStatistics::setParams", "statisticsType is out of range");
            }
            else {
               _tunableParams.statisticsType = statisticsType;
            }
         }
         break;
      }
      case FrameStatisticsParamId::kAll: {
         const FrameStatisticsTunableParams<T> *pParams = static_cast<const FrameStatisticsTunableParams<T> *>(value);
         if (size < sizeof(FrameStatisticsTunableParams<T>)) {
            errorCtx.setInvalidParameterError("FrameStatistics::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else if (pParams->statisticsType > 10U) {
            errorCtx.setInvalidParameterError("FrameStatistics::setParams", "statisticsType is out of range");
         }
         else {
            _tunableParams.statisticsType = pParams->statisticsType;
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("FrameStatistics::setParams", "Invalid paramId");
         break;
      }
   }

   // The kernel holds the statistic: hand it the new value
   if (errorCtx.isSuccess()) {
      AUDIOLIB_frameStatistics_SetArgs kerSetArgs;
      kerSetArgs.statisticsType = _tunableParams.statisticsType;
      AUDIOLIB_STATUS status    = AUDIOLIB_frameStatistics_set(_handle.get(), &kerSetArgs);
      errorCtx.remapXLIBError(status, "AUDIOLIB_frameStatistics_set");
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool FrameStatistics<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("FrameStatistics::getParams", "value pointer is null");
   }
   else if (size == nullptr) {
      errorCtx.setNullPointerError("FrameStatistics::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<FrameStatisticsParamId>(paramId)) {
      case FrameStatisticsParamId::kStatisticsType: {
         if (*size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("FrameStatistics::getParams", "Value size smaller than expected");
         }
         else {
            memcpy(value, &_tunableParams.statisticsType, sizeof(uint32_t));
         }
         *size = sizeof(uint32_t);
         break;
      }
      case FrameStatisticsParamId::kAll: {
         FrameStatisticsTunableParams<T> *pParams = static_cast<FrameStatisticsTunableParams<T> *>(value);
         if (*size < sizeof(FrameStatisticsTunableParams<T>)) {
            errorCtx.setInvalidParameterError("FrameStatistics::getParams", "Value size smaller than expected");
         }
         else {
            pParams->statisticsType = _tunableParams.statisticsType;
         }
         *size = sizeof(FrameStatisticsTunableParams<T>);
         break;
      }
      default:
         errorCtx.setInvalidParameterError("FrameStatistics::getParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template class FrameStatistics<float>;
template class FrameStatistics<double>;

} // namespace AUDIOLIB
} // namespace TISP
