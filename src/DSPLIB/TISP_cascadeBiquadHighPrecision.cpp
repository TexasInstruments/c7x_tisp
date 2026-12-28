// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_DSPLIB_common.hpp"
#include <TISP_cascadeBiquadHighPrecision.hpp>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace DSPLIB {

//! [DSPLIB_cascadeBiquadHighPrecision constructor]

template <typename T>
CascadeBiquadHighPrecision<T>::CascadeBiquadHighPrecision(
    const TISP_BufDescList                           *pInputs,
    const TISP_BufDescList                           *pOutputs,
    const TISP_BufDescList                           *pStates,
    const CascadeBiquadHighPrecisionConfig           *pConfig,
    const CascadeBiquadHighPrecisionTunableParams<T> *pDefaultTunableParams,
    const char                                       *nodeName,
    uint32_t                                          nodeId,
    ErrorCtxt                                        &errorCtx)
    : _in{}, _out{}, _state{}, _coeffs(nullptr), _numStages(0U), _numSets(1U), _bypassMode(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("CascadeBiquadHighPrecision constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("CascadeBiquadHighPrecision constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else if ((pConfig->numStages == 0U) || (!(pConfig->smoothingTimeMs >= 0.0F)) || (!(pConfig->sampleRate > 0.0F))) {
      errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision constructor",
                                        "numStages must be > 0, smoothingTimeMs >= 0 and sampleRate > 0");
   }
   else if (pDefaultTunableParams->pRawCoeffs == nullptr) {
      errorCtx.setNullPointerError("CascadeBiquadHighPrecision constructor",
                                   "coefficient pointer pDefaultTunableParams->pRawCoeffs is null");
   }
   else if (pDefaultTunableParams->bypassMode > 1U) {
      errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision constructor",
                                        "bypass mode must be either zero or one");
   }
   else {
      /* Nothing to do here */
   }

   /* buffer checks (skipped once an error is set): one input, one output, and two state buffers */

   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "CascadeBiquadHighPrecision constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "CascadeBiquadHighPrecision constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, 2U, 2U, "CascadeBiquadHighPrecision constructor (states)", errorCtx)) {
      _in    = pInputs->pDesc[0];
      _out   = pOutputs->pDesc[0];
      _state = pStates->pDesc[0];

      if ((_in.isInterleave != 1U) || (_out.isInterleave != 1U)) {
         errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision constructor",
                                           "input and output must be interleaved");
      }
      else if (_in.pitchBytes != _out.pitchBytes) {
         errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision constructor",
                                           "input and output must have the same pitch");
      }
      else if ((reinterpret_cast<uintptr_t>(_in.pBuf) <
                (reinterpret_cast<uintptr_t>(_out.pBuf) + (_out.pitchBytes * _out.height))) &&
               (reinterpret_cast<uintptr_t>(_out.pBuf) <
                (reinterpret_cast<uintptr_t>(_in.pBuf) + (_in.pitchBytes * _in.height)))) {
         errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision constructor",
                                           "input and output buffers must not overlap");
      }
      else if ((pStates->pDesc[1].pitchBytes * pStates->pDesc[1].height) < // NOLINT(MISRA.PTR.ARITH)
               (calcCoeffsSize(_in.width, *pConfig) * sizeof(T))) {
         errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision constructor",
                                           "state [1] is smaller than calcCoeffsSize(channels, config)");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      _coeffs     = static_cast<T *>(pStates->pDesc[1].pBuf); // NOLINT(MISRA.PTR.ARITH)
      _numStages  = pConfig->numStages;
      _numSets    = pConfig->enableNChCoeffs ? _in.width : 1U;
      _bypassMode = pDefaultTunableParams->bypassMode;

      /* initialize _params and bufParams with the node parameters */

      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "size=%zu,numChannels=%zu,numStages=%zu,enableNChCoeffs=%u", _in.height, _in.width, _numStages,
                      pConfig->enableNChCoeffs ? 1U : 0U);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /****************************************************************************************/
      /* initialize data structures required by DSPLIB_cascadeBiquadHighPrecision from DSPLIB */
      /****************************************************************************************/

      DSPLIB_cascadeBiquadHighPrecision_InitArgs kerInitArgs{};
      kerInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.dataSize        = static_cast<uint32_t>(_in.height);
      kerInitArgs.numChannels     = static_cast<uint32_t>(_in.width);
      kerInitArgs.numStages       = static_cast<uint32_t>(_numStages);
      kerInitArgs.enableNChCoeffs = pConfig->enableNChCoeffs ? 1U : 0U;
      kerInitArgs.enableSmoothing = (pConfig->smoothingTimeMs > 0.0F) ? 1U : 0U;

      /* a smoothing time of 0 gives a coefficient of 1, the kernel then runs without its smoothing instance */

      DSPLIB_STATUS status = DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff(
          pConfig->smoothingTimeMs, pConfig->sampleRate, kerInitArgs.dataSize, &kerInitArgs.smoothingCoeff);

      DSPLIB_bufParams2D_t bufParamsIn        = TISP_toDsplibBufParams2D<T>(_in);
      DSPLIB_bufParams2D_t bufParamsOut       = TISP_toDsplibBufParams2D<T>(_out);
      DSPLIB_bufParams2D_t bufParamsFilterVar = TISP_toDsplibBufParams2D<T>(_state);
      DSPLIB_bufParams2D_t bufParamsFilterCoeff;

      if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff")) {
         status = DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc(
             static_cast<uint32_t>(DSPLIB_element_dType<T>::value), kerInitArgs.numStages, kerInitArgs.numChannels,
             kerInitArgs.enableNChCoeffs, kerInitArgs.enableSmoothing, &bufParamsFilterCoeff);

         if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc")) {
            _handle = make_unique_handle<char>(DSPLIB_cascadeBiquadHighPrecision_getHandleSize(&kerInitArgs));

            if (!_handle) {
               errorCtx.setMemoryError("CascadeBiquadHighPrecision constructor",
                                       "failed to allocate cascadeBiquadHighPrecision handle");
            }
            else {
               /***************************************************************************/
               /* validate parameters before init                                         */
               /***************************************************************************/

               status = DSPLIB_cascadeBiquadHighPrecision_init_checkParams(_handle.get(), &bufParamsIn,
                                                                           &bufParamsFilterCoeff, &bufParamsFilterVar,
                                                                           &bufParamsOut, &kerInitArgs);

               if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_init_checkParams")) {
                  status = DSPLIB_cascadeBiquadHighPrecision_init(_handle.get(), &bufParamsIn, &bufParamsFilterCoeff,
                                                                  &bufParamsFilterVar, &bufParamsOut, &kerInitArgs);

                  if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_init")) {
                     /* shared coefficients are already in the layout of the kernel, only per channel sets are
                        reordered */

                     const size_t numRawCoeffs =
                         _numSets * _numStages *
                         static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS);
                     if (_numSets > 1U) {
                        _rawReorder = std::make_unique<T[]>(numRawCoeffs);
                     }
                     _rawTarget = std::make_unique<T[]>(numRawCoeffs);

                     cleanInternalBuffers();

                     /* the first set of the kernel is applied at once, also with smoothing */

                     (void) loadCoeffs(pDefaultTunableParams->pRawCoeffs, errorCtx);
                  }
               }
            }
         }
      }
   }
}

//! [DSPLIB_cascadeBiquadHighPrecision constructor]

template <typename T> void *CascadeBiquadHighPrecision<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _in.pBuf : nullptr;
}

template <typename T> void *CascadeBiquadHighPrecision<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _out.pBuf : nullptr;
}

template <typename T> size_t CascadeBiquadHighPrecision<T>::getNumInputs() const noexcept { return 1U; }

template <typename T> size_t CascadeBiquadHighPrecision<T>::getNumOutputs() const noexcept { return 1U; }

template <typename T> void CascadeBiquadHighPrecision<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void CascadeBiquadHighPrecision<T>::bypassCopy() noexcept
{
   const size_t rowBytes = _in.width * sizeof(T);

   if (_in.pBuf != _out.pBuf) {
      if ((_in.pitchBytes == rowBytes) && (_out.pitchBytes == rowBytes)) {
         (void) memcpy(_out.pBuf, _in.pBuf, rowBytes * _in.height);
      }
      else {
         uint8_t       *pDst = static_cast<uint8_t *>(_out.pBuf);
         const uint8_t *pSrc = static_cast<const uint8_t *>(_in.pBuf);

         for (size_t rowIdx = 0U; rowIdx < _in.height; rowIdx++) {
            (void) memcpy(&pDst[rowIdx * _out.pitchBytes], &pSrc[rowIdx * _in.pitchBytes], // NOLINT(MISRA.PTR.ARITH)
                          rowBytes);
         }
      }
   }
}

template <typename T> bool CascadeBiquadHighPrecision<T>::loadCoeffs(const T *pRawCoeffs, ErrorCtxt &errorCtx) noexcept
{
   DSPLIB_STATUS status    = DSPLIB_SUCCESS;
   const T      *pKerCoeff = pRawCoeffs;
   bool          accepted  = false;
   const size_t  rawCoeffBytes =
       _numSets * _numStages * static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS) * sizeof(T);

   /* the kernel takes per channel coefficients channel-minor, [numStages * 5][numSets] */

   if (_numSets > 1U) {
      status = DSPLIB_cascadeBiquadHighPrecision_reorderCoeffs(
          static_cast<uint32_t>(_numStages), static_cast<uint32_t>(_numSets), 1U, pRawCoeffs, _rawReorder.get());
      pKerCoeff = _rawReorder.get();
   }

   if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_reorderCoeffs")) {
      status   = DSPLIB_cascadeBiquadHighPrecision_set(_handle.get(), pKerCoeff, _coeffs);
      accepted = errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_set");
   }

   /* the kernel keeps no direct-form copy of the target, the node keeps one for getParams */

   if (accepted && (_rawTarget.get() != pRawCoeffs)) {
      (void) memcpy(_rawTarget.get(), pRawCoeffs, rawCoeffBytes);
   }

   return accepted;
}

template <typename T> void CascadeBiquadHighPrecision<T>::exec() noexcept
{
   if (_bypassMode != 0U) {
      bypassCopy();
   }
   else {
      DSPLIB_cascadeBiquadHighPrecision_exec(_handle.get(), _in.pBuf, _coeffs, _state.pBuf, _out.pBuf);
   }
}

template <typename T>
bool CascadeBiquadHighPrecision<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   const size_t rawCoeffBytes =
       _numSets * _numStages * static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS) * sizeof(T);

   if (value == nullptr) {
      errorCtx.setNullPointerError("CascadeBiquadHighPrecision::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<CascadeBiquadHighPrecisionParamId>(paramId)) {
      case CascadeBiquadHighPrecisionParamId::kFilterCoeffs: {
         if (size < rawCoeffBytes) {
            errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::setParams",
                                              "Value size smaller than expected for kFilterCoeffs");
         }
         else {
            (void) loadCoeffs(static_cast<const T *>(value), errorCtx);
         }
         break;
      }
      case CascadeBiquadHighPrecisionParamId::kBypass: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::setParams",
                                              "Value size smaller than expected for kBypass");
         }
         else {
            uint32_t bypassMode = 0U;
            (void) memcpy(&bypassMode, value, sizeof(uint32_t));
            if (bypassMode > 1U) {
               errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::setParams",
                                                 "bypass mode must be either zero or one");
            }
            else {
               /* leaving bypass: the filter variables are stale, so resume from a cold start */

               if ((_bypassMode != 0U) && (bypassMode == 0U)) {
                  cleanInternalBuffers();
               }
               _bypassMode = bypassMode;
            }
         }
         break;
      }
      case CascadeBiquadHighPrecisionParamId::kAll: {
         const CascadeBiquadHighPrecisionTunableParams<T> *pParams =
             static_cast<const CascadeBiquadHighPrecisionTunableParams<T> *>(value);
         if (size < sizeof(CascadeBiquadHighPrecisionTunableParams<T>)) {
            errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else if (pParams->pRawCoeffs == nullptr) {
            errorCtx.setNullPointerError("CascadeBiquadHighPrecision::setParams",
                                         "coefficient pointer pRawCoeffs is null");
         }
         else if (pParams->bypassMode > 1U) {
            errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::setParams",
                                              "bypass mode must be either zero or one");
         }
         else {
            /* coefficients go first: the mode and state only change once the coefficients are accepted */

            if (loadCoeffs(pParams->pRawCoeffs, errorCtx)) {
               if ((_bypassMode != 0U) && (pParams->bypassMode == 0U)) {
                  cleanInternalBuffers();
               }
               _bypassMode = pParams->bypassMode;
            }
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::setParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool CascadeBiquadHighPrecision<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   const size_t rawCoeffBytes =
       _numSets * _numStages * static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS) * sizeof(T);

   if (size == nullptr) {
      errorCtx.setNullPointerError("CascadeBiquadHighPrecision::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<CascadeBiquadHighPrecisionParamId>(paramId)) {
      case CascadeBiquadHighPrecisionParamId::kFilterCoeffs: {
         if (value == nullptr) {
            errorCtx.setNullPointerError("CascadeBiquadHighPrecision::getParams", "value pointer is null");
         }
         else if (*size < rawCoeffBytes) {
            errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::getParams",
                                              "Provided buffer size is too small for kFilterCoeffs");
         }
         else {
            (void) memcpy(value, _rawTarget.get(), rawCoeffBytes);
         }
         *size = rawCoeffBytes;
         break;
      }
      case CascadeBiquadHighPrecisionParamId::kBypass: {
         if (value == nullptr) {
            errorCtx.setNullPointerError("CascadeBiquadHighPrecision::getParams", "value pointer is null");
         }
         else if (*size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::getParams",
                                              "Provided buffer size is too small for kBypass");
         }
         else {
            (void) memcpy(value, &_bypassMode, sizeof(uint32_t));
         }
         *size = sizeof(uint32_t);
         break;
      }
      case CascadeBiquadHighPrecisionParamId::kAll: {
         CascadeBiquadHighPrecisionTunableParams<T> *pParams =
             static_cast<CascadeBiquadHighPrecisionTunableParams<T> *>(value);
         if (pParams == nullptr) {
            errorCtx.setNullPointerError("CascadeBiquadHighPrecision::getParams", "value pointer is null");
         }
         else if (*size < sizeof(CascadeBiquadHighPrecisionTunableParams<T>)) {
            errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::getParams",
                                              "Provided buffer size is too small for kAll");
         }
         else {
            if (pParams->pRawCoeffs != nullptr) {
               (void) memcpy(pParams->pRawCoeffs, _rawTarget.get(), rawCoeffBytes);
            }
            pParams->bypassMode = _bypassMode;
         }
         *size = sizeof(CascadeBiquadHighPrecisionTunableParams<T>);
         break;
      }
      default:
         errorCtx.setInvalidParameterError("CascadeBiquadHighPrecision::getParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T> void CascadeBiquadHighPrecision<T>::cleanInternalBuffers() noexcept
{
   if (_state.pBuf != nullptr) {
      (void) memset(_state.pBuf, 0, _state.pitchBytes * _state.height);
   }
}

template <typename T>
size_t CascadeBiquadHighPrecision<T>::calcCoeffsSize(size_t                                  numChannels,
                                                     const CascadeBiquadHighPrecisionConfig &config) noexcept
{
   DSPLIB_bufParams2D_t bufParamsFilterCoeff{};

   const DSPLIB_STATUS status = DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc(
       static_cast<uint32_t>(DSPLIB_element_dType<T>::value), static_cast<uint32_t>(config.numStages),
       static_cast<uint32_t>(numChannels), config.enableNChCoeffs ? 1U : 0U, (config.smoothingTimeMs > 0.0F) ? 1U : 0U,
       &bufParamsFilterCoeff);

   return (status == DSPLIB_SUCCESS) ? ((static_cast<size_t>(bufParamsFilterCoeff.dim_y) *
                                         static_cast<size_t>(bufParamsFilterCoeff.stride_y)) /
                                        sizeof(T))
                                     : 0U;
}

template class CascadeBiquadHighPrecision<float>;

} // namespace DSPLIB
} // namespace TISP
