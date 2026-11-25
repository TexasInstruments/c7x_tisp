// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_pulseGenerator.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

template <typename T>
PulseGenerator<T>::PulseGenerator(const TISP_BufDescList               *pInputs,
                                  const TISP_BufDescList               *pOutputs,
                                  const PulseGeneratorConfig           *pConfig,
                                  const PulseGeneratorTunableParams<T> *pDefaultTunableParams,
                                  const char                           *nodeName,
                                  uint32_t                              nodeId,
                                  ErrorCtxt                            &errorCtx)
    : _out{}, _config{}, _tunableParams{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("PulseGenerator constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("PulseGenerator constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   // Buffer checks (skipped once an error is set): no input, one output
   if (TISP_checkBufDescList<T>(pInputs, 0U, 0U, "PulseGenerator constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "PulseGenerator constructor (outputs)", errorCtx)) {
      _out = pOutputs->pDesc[0];

      if (((_out.isInterleave == 1U) ? _out.width : _out.height) != 1U) {
         errorCtx.setInvalidParameterError("PulseGenerator constructor", "output 0 must have one channel");
      }
      else if ((_config.samplingRate < 1) || (_config.samplingRate > 192000)) {
         errorCtx.setInvalidParameterError("PulseGenerator constructor", "samplingRate is out of range");
      }
      else {
         (void) checkTunableParams(_tunableParams, "PulseGenerator constructor", errorCtx);
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters (source node: no input buffer)
      const size_t numSamples = (_out.isInterleave == 1U) ? _out.height : _out.width;
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "numSamples=%zu,samplingRate=%d", numSamples,
                      static_cast<int>(_config.samplingRate));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, nullptr, pOutputs);

      AUDIOLIB_pulseGenerator_InitArgs kerInitArgs;
      kerInitArgs.funcStyle    = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.samplingRate = _config.samplingRate;
      // The kernel reads its per-lane sample counts with vector loads: the handle must be 64-byte aligned
      _handle = handleAllocator().allocate64ByteAligned<char>(AUDIOLIB_pulseGenerator_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("PulseGenerator constructor", "failed to allocate pulseGenerator handle");
      }
      else {
         AUDIOLIB_bufParams1D_t bufParamsOut;
         bufParamsOut.data_type = AUDIOLIB_element_dType<T>::value;
         bufParamsOut.dim_x     = static_cast<uint32_t>(numSamples);
         AUDIOLIB_STATUS status = AUDIOLIB_pulseGenerator_init_checkParams(_handle.get(), &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "AUDIOLIB_pulseGenerator_init_checkParams")) {
            status = AUDIOLIB_pulseGenerator_init(_handle.get(), &bufParamsOut, &kerInitArgs);
            errorCtx.remapXLIBError(status, "AUDIOLIB_pulseGenerator_init");
         }
      }

      if (errorCtx.isSuccess()) {
         applyTunableParams(_tunableParams, errorCtx);
      }
   }
}

template <typename T>
bool PulseGenerator<T>::checkTunableParams(const PulseGeneratorTunableParams<T> &params,
                                           const char                           *funcName,
                                           ErrorCtxt                            &errorCtx) noexcept
{
   if ((params.period < 0.0f) || (params.period > 10000.0f)) {
      errorCtx.setInvalidParameterError(funcName, "period is out of range");
   }
   else if ((params.onTime < 0.0f) || (params.onTime > 10000.0f)) {
      errorCtx.setInvalidParameterError(funcName, "onTime is out of range");
   }
   else if ((params.isOn < 0) || (params.isOn > 1)) {
      errorCtx.setInvalidParameterError(funcName, "isOn is out of range");
   }
   else {
      /* Nothing to do here */
   }

   return errorCtx.isSuccess();
}

template <typename T>
void PulseGenerator<T>::applyTunableParams(const PulseGeneratorTunableParams<T> &params, ErrorCtxt &errorCtx) noexcept
{
   AUDIOLIB_pulseGenerator_SetArgs kerSetArgs;
   kerSetArgs.period      = params.period;
   kerSetArgs.onTime      = params.onTime;
   kerSetArgs.isOn        = params.isOn;
   AUDIOLIB_STATUS status = AUDIOLIB_pulseGenerator_set(_handle.get(), &kerSetArgs);
   errorCtx.remapXLIBError(status, "AUDIOLIB_pulseGenerator_set");

   if (errorCtx.isSuccess()) {
      _tunableParams = params;
   }
}

template <typename T> void *PulseGenerator<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t PulseGenerator<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void PulseGenerator<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void PulseGenerator<T>::exec() noexcept
{
   AUDIOLIB_pulseGenerator_exec(_handle.get(), _out.pBuf);
}

template <typename T>
bool PulseGenerator<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   PulseGeneratorTunableParams<T> params = _tunableParams;

   if (value == nullptr) {
      errorCtx.setNullPointerError("PulseGenerator::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<PulseGeneratorParamId>(paramId)) {
      case PulseGeneratorParamId::kPeriod: {
         if (size < sizeof(params.period)) {
            errorCtx.setInvalidParameterError("PulseGenerator::setParams",
                                              "Value size smaller than expected for kPeriod");
         }
         else {
            (void) memcpy(&params.period, value, sizeof(params.period));
         }
         break;
      }
      case PulseGeneratorParamId::kOnTime: {
         if (size < sizeof(params.onTime)) {
            errorCtx.setInvalidParameterError("PulseGenerator::setParams",
                                              "Value size smaller than expected for kOnTime");
         }
         else {
            (void) memcpy(&params.onTime, value, sizeof(params.onTime));
         }
         break;
      }
      case PulseGeneratorParamId::kIsOn: {
         if (size < sizeof(params.isOn)) {
            errorCtx.setInvalidParameterError("PulseGenerator::setParams",
                                              "Value size smaller than expected for kIsOn");
         }
         else {
            (void) memcpy(&params.isOn, value, sizeof(params.isOn));
         }
         break;
      }
      case PulseGeneratorParamId::kAll: {
         if (size < sizeof(PulseGeneratorTunableParams<T>)) {
            errorCtx.setInvalidParameterError("PulseGenerator::setParams", "Value size smaller than expected for kAll");
         }
         else {
            params = *static_cast<const PulseGeneratorTunableParams<T> *>(value);
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("PulseGenerator::setParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess() && checkTunableParams(params, "PulseGenerator::setParams", errorCtx)) {
      applyTunableParams(params, errorCtx);
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool PulseGenerator<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = 0U;
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("PulseGenerator::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<PulseGeneratorParamId>(paramId)) {
      case PulseGeneratorParamId::kPeriod:
         expectedSize = sizeof(_tunableParams.period);
         pSrc         = &_tunableParams.period;
         break;
      case PulseGeneratorParamId::kOnTime:
         expectedSize = sizeof(_tunableParams.onTime);
         pSrc         = &_tunableParams.onTime;
         break;
      case PulseGeneratorParamId::kIsOn:
         expectedSize = sizeof(_tunableParams.isOn);
         pSrc         = &_tunableParams.isOn;
         break;
      case PulseGeneratorParamId::kAll:
         expectedSize = sizeof(PulseGeneratorTunableParams<T>);
         break;
      default:
         errorCtx.setInvalidParameterError("PulseGenerator::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("PulseGenerator::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("PulseGenerator::getParams", "Value size smaller than expected");
      }
      else if (static_cast<PulseGeneratorParamId>(paramId) == PulseGeneratorParamId::kAll) {
         PulseGeneratorTunableParams<T> *pParams = static_cast<PulseGeneratorTunableParams<T> *>(value);
         *pParams                                = _tunableParams;
      }
      else if (value != pSrc) {
         (void) memcpy(value, pSrc, expectedSize);
      }
      else {
         /* Nothing to do here */
      }
      *size = expectedSize;
   }

   return errorCtx.isSuccess();
}

template class PulseGenerator<float>;

} // namespace AUDIOLIB
} // namespace TISP
