// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_DSPLIB_common.hpp"
#include <TISP_parametricBiquadCascade.hpp>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace DSPLIB {

//! [DSPLIB_cascadeBiquadHighPrecision constructor]

template <typename T>
ParametricBiquadCascade<T>::ParametricBiquadCascade(
    const TISP_BufDescList                        *pInputs,
    const TISP_BufDescList                        *pOutputs,
    const TISP_BufDescList                        *pStates,
    const ParametricBiquadCascadeConfig           *pConfig,
    const ParametricBiquadCascadeTunableParams<T> *pDefaultTunableParams,
    const char                                    *nodeName,
    uint32_t                                       nodeId,
    ErrorCtxt                                     &errorCtx)
    : _in{}, _out{}, _state{}, _config{}, _tunableParams{}, _numSets(0U), _coeffs(nullptr), _rawCoeffs(nullptr),
      _smoothState(nullptr), _coeffPitch(0U), _setImpl{nullptr}, _execImpl{nullptr}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("ParametricBiquadCascade constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("ParametricBiquadCascade constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   // [0] filter state and [1] coefficients always; [2] designed coefficients for high precision and the ramp, [3] ramp
   // state for a direct form with smoothingTime > 0. Up to 4 are accepted; the ones the config does not use are ignored
   const bool   isHighPrecision = (_config.biquadForm == kParametricBiquadFormHighPrecision);
   const bool   hasRamp         = !isHighPrecision && (_config.smoothingTime > 0.0f);
   const bool   hasRawCoeffs    = isHighPrecision || hasRamp;
   const size_t minNumStates    = 2U + (hasRawCoeffs ? 1U : 0U) + (hasRamp ? 1U : 0U);

   // Buffer checks (skipped once an error is set): one input, one output, and minNumStates to 4 state buffers
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "ParametricBiquadCascade constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "ParametricBiquadCascade constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, minNumStates, 4U, "ParametricBiquadCascade constructor (states)", errorCtx)) {
      _in      = pInputs->pDesc[0];
      _out     = pOutputs->pDesc[0];
      _state   = pStates->pDesc[0];
      _numSets = _config.enableNChCoeffs ? _in.width : 1U;

      if ((_in.isInterleave != 1U) || (_out.isInterleave != 1U)) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade constructor",
                                           "input and output must be interleaved");
      }
      else if (_config.numStages == 0U) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade constructor", "numStages must be at least one");
      }
      else if (!(_config.sampleRate > 0.0f)) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade constructor", "sampleRate is out of range");
      }
      else if (!(_config.smoothingTime >= 0.0f)) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade constructor", "smoothingTime is out of range");
      }
      else if ((_config.biquadForm < static_cast<uint32_t>(DSPLIB_BIQUAD_DF1)) ||
               (_config.biquadForm > kParametricBiquadFormHighPrecision)) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade constructor", "biquadForm is out of range");
      }
      else if ((_state.width != _in.width) ||
               (_state.height != (_config.numStages *
                                  ((_config.biquadForm == static_cast<uint32_t>(DSPLIB_BIQUAD_DF1))
                                       ? static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF1)
                                       : static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS))))) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade constructor",
                                           "state must have one column per channel and numStages x 2 rows "
                                           "(x 4 for DSPLIB_BIQUAD_DF1)");
      }
      else if ((pStates->pDesc[1].pitchBytes * pStates->pDesc[1].height) <
               (calcCoeffsSize(_in.width, _config) * sizeof(float))) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade constructor",
                                           "state [1] is smaller than calcCoeffsSize(channels, config)");
      }
      else if (hasRawCoeffs && ((pStates->pDesc[2].pitchBytes * pStates->pDesc[2].height) <
                                (calcRawCoeffsSize(_in.width, _config) * sizeof(float)))) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade constructor",
                                           "state [2] is smaller than calcRawCoeffsSize(channels, config)");
      }
      else if (hasRamp && ((pStates->pDesc[3].pitchBytes * pStates->pDesc[3].height) <
                           (calcRampStateSize(_in.width, _config) * sizeof(float)))) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade constructor",
                                           "state [3] is smaller than calcRampStateSize(channels, config)");
      }
      else {
         (void) checkTunableParams(_tunableParams, "ParametricBiquadCascade constructor", errorCtx);
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "size=%zu,numChannels=%zu,numStages=%zu,biquadForm=%u", _in.height, _in.width, _config.numStages,
                      _config.biquadForm);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      DSPLIB_bufParams2D_t bufParamsIn        = TISP_toDsplibBufParams2D<T>(_in);
      DSPLIB_bufParams2D_t bufParamsOut       = TISP_toDsplibBufParams2D<T>(_out);
      DSPLIB_bufParams2D_t bufParamsFilterVar = TISP_toDsplibBufParams2D<T>(_state);
      float                smoothingCoeff     = 1.0f;

      DSPLIB_STATUS status = DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff(
          _config.smoothingTime, _config.sampleRate, static_cast<uint32_t>(_in.height), &smoothingCoeff);

      if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff")) {
         _coeffs      = static_cast<float *>(pStates->pDesc[1].pBuf);
         _rawCoeffs   = hasRawCoeffs ? static_cast<float *>(pStates->pDesc[2].pBuf) : nullptr;
         _smoothState = hasRamp ? static_cast<float *>(pStates->pDesc[3].pBuf) : nullptr;

         if (_config.biquadForm == kParametricBiquadFormHighPrecision) {
            initHighPrecision(&bufParamsIn, &bufParamsFilterVar, &bufParamsOut, smoothingCoeff, errorCtx);
         }
         else {
            initDirectForm(&bufParamsIn, &bufParamsFilterVar, &bufParamsOut, smoothingCoeff, errorCtx);
         }
      }

      // Load the default design without a ramp
      if (errorCtx.isSuccess()) {
         cleanInternalBuffers();
         applyTunableParams(_tunableParams, "ParametricBiquadCascade constructor", errorCtx);
      }
   }
}

//! [DSPLIB_cascadeBiquadHighPrecision constructor]

template <typename T>
void ParametricBiquadCascade<T>::initHighPrecision(DSPLIB_bufParams2D_t *pBufParamsIn,
                                                   DSPLIB_bufParams2D_t *pBufParamsFilterVar,
                                                   DSPLIB_bufParams2D_t *pBufParamsOut,
                                                   float                 smoothingCoeff,
                                                   ErrorCtxt            &errorCtx) noexcept
{
   /****************************************************************************************/
   /* Initialize data structures required by DSPLIB_cascadeBiquadHighPrecision from DSPLIB */
   /****************************************************************************************/

   DSPLIB_cascadeBiquadHighPrecision_InitArgs kerInitArgs{};
   kerInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
   kerInitArgs.dataSize        = static_cast<uint32_t>(_in.height);
   kerInitArgs.numChannels     = static_cast<uint32_t>(_in.width);
   kerInitArgs.numStages       = static_cast<uint32_t>(_config.numStages);
   kerInitArgs.enableNChCoeffs = _config.enableNChCoeffs ? 1U : 0U;
   kerInitArgs.enableSmoothing = (_config.smoothingTime > 0.0f) ? 1U : 0U;
   kerInitArgs.smoothingCoeff  = smoothingCoeff;

   DSPLIB_bufParams2D_t bufParamsFilterCoeff;

   DSPLIB_STATUS status = DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc(
       static_cast<uint32_t>(DSPLIB_element_dType<T>::value), kerInitArgs.numStages, kerInitArgs.numChannels,
       kerInitArgs.enableNChCoeffs, kerInitArgs.enableSmoothing, &bufParamsFilterCoeff);

   if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc")) {
      const size_t coeffElems =
          (static_cast<size_t>(bufParamsFilterCoeff.dim_y) * static_cast<size_t>(bufParamsFilterCoeff.stride_y)) /
          sizeof(float);

      // The kernel reads its handle and coefficient rows with vector loads: both must be 64-byte aligned
      _handle =
          handleAllocator().allocate64ByteAligned<char>(DSPLIB_cascadeBiquadHighPrecision_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("ParametricBiquadCascade constructor",
                                 "failed to allocate cascadeBiquadHighPrecision handle");
      }
      else {
         // The padding columns of the coefficient rows are read by the vector filter and ramp steps: start them at 0
         (void) memset(_coeffs, 0, coeffElems * sizeof(float));

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/

         status = DSPLIB_cascadeBiquadHighPrecision_init_checkParams(_handle.get(), pBufParamsIn, &bufParamsFilterCoeff,
                                                                     pBufParamsFilterVar, pBufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from DSPLIB to set SE/SA params                         */
         /******************************************************************************/

         if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_init_checkParams")) {
            status = DSPLIB_cascadeBiquadHighPrecision_init(_handle.get(), pBufParamsIn, &bufParamsFilterCoeff,
                                                            pBufParamsFilterVar, pBufParamsOut, &kerInitArgs);
            if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_init")) {
               _setImpl  = &ParametricBiquadCascade::setHighPrecision;
               _execImpl = &ParametricBiquadCascade::execHighPrecision;
            }
         }
      }
   }
}

template <typename T>
void ParametricBiquadCascade<T>::initDirectForm(DSPLIB_bufParams2D_t *pBufParamsIn,
                                                DSPLIB_bufParams2D_t *pBufParamsFilterVar,
                                                DSPLIB_bufParams2D_t *pBufParamsOut,
                                                float                 smoothingCoeff,
                                                ErrorCtxt            &errorCtx) noexcept
{
   /***************************************************************************/
   /* Initialize data structures required by DSPLIB_cascadeBiquad from DSPLIB */
   /***************************************************************************/

   DSPLIB_cascadeBiquad_InitArgs kerInitArgs{};
   kerInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
   kerInitArgs.dataSize        = static_cast<uint32_t>(_in.height);
   kerInitArgs.numChannels     = static_cast<uint32_t>(_in.width);
   kerInitArgs.numStages       = static_cast<uint32_t>(_config.numStages);
   kerInitArgs.enableNChCoeffs = _config.enableNChCoeffs ? 1U : 0U;
   kerInitArgs.biquadForm      = _config.biquadForm;

   DSPLIB_bufParams2D_t bufParamsFilterCoeff;

   DSPLIB_STATUS status = DSPLIB_cascadeBiquad_get_coefficientsBufferDesc(
       static_cast<uint32_t>(DSPLIB_element_dType<T>::value), kerInitArgs.numStages, kerInitArgs.numChannels,
       kerInitArgs.biquadForm, kerInitArgs.enableNChCoeffs, &bufParamsFilterCoeff);

   if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquad_get_coefficientsBufferDesc")) {
      const size_t coeffElems =
          (static_cast<size_t>(bufParamsFilterCoeff.dim_y) * static_cast<size_t>(bufParamsFilterCoeff.stride_y)) /
          sizeof(float);

      // Shared design: one row of numStages * 5 coefficients; per channel: rows of numChannels padded to a vector
      _coeffPitch = _config.enableNChCoeffs ? (static_cast<size_t>(bufParamsFilterCoeff.stride_y) / sizeof(float)) : 1U;

      _handle = handleAllocator().allocate64ByteAligned<char>(DSPLIB_cascadeBiquad_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("ParametricBiquadCascade constructor", "failed to allocate cascadeBiquad handle");
      }
      else {
         // The padding columns of the coefficient rows are read by the vector filter and ramp steps: start them at 0
         (void) memset(_coeffs, 0, coeffElems * sizeof(float));

         status = DSPLIB_cascadeBiquad_init_checkParams(_handle.get(), pBufParamsIn, &bufParamsFilterCoeff,
                                                        pBufParamsFilterVar, pBufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquad_init_checkParams")) {
            status = DSPLIB_cascadeBiquad_init(_handle.get(), pBufParamsIn, &bufParamsFilterCoeff, pBufParamsFilterVar,
                                               pBufParamsOut, &kerInitArgs);
            if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquad_init")) {
               _setImpl  = &ParametricBiquadCascade::setDirectForm;
               _execImpl = &ParametricBiquadCascade::execDirectForm;
            }
         }
      }
   }

   /**************************************************************************************************/
   /* With smoothingTime > 0, DSPLIB_cascadeBiquadCoeffSmoothing ramps the direct-form coefficients */
   /**************************************************************************************************/

   if (errorCtx.isSuccess() && (_config.smoothingTime > 0.0f)) {
      DSPLIB_cascadeBiquadCoeffSmoothing_InitArgs smoothInitArgs{};
      smoothInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
      smoothInitArgs.numStages       = kerInitArgs.numStages;
      smoothInitArgs.numChannels     = kerInitArgs.numChannels;
      smoothInitArgs.enableNChCoeffs = kerInitArgs.enableNChCoeffs;
      smoothInitArgs.outFormat       = DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_OUT_DF;
      smoothInitArgs.smoothingCoeff  = smoothingCoeff;

      // The ramp writes rows (stage * 5) + c of the coefficient buffer; a shared design is one row of single floats
      DSPLIB_bufParams2D_t bufParamsSmoothOut = bufParamsFilterCoeff;
      if (!_config.enableNChCoeffs) {
         bufParamsSmoothOut.dim_x    = 1U;
         bufParamsSmoothOut.dim_y    = kerInitArgs.numStages * DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_NUM_COEFS;
         bufParamsSmoothOut.stride_y = static_cast<int32_t>(sizeof(float));
      }
      DSPLIB_bufParams2D_t bufParamsSmoothState;

      status = DSPLIB_cascadeBiquadCoeffSmoothing_getStateBufferDesc(
          static_cast<uint32_t>(DSPLIB_element_dType<T>::value), smoothInitArgs.numStages, smoothInitArgs.numChannels,
          smoothInitArgs.enableNChCoeffs, &bufParamsSmoothState);

      if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_getStateBufferDesc")) {
         const size_t stateElems =
             (static_cast<size_t>(bufParamsSmoothState.dim_y) * static_cast<size_t>(bufParamsSmoothState.stride_y)) /
             sizeof(float);

         _smoothHandle = handleAllocator().allocate64ByteAligned<char>(
             DSPLIB_cascadeBiquadCoeffSmoothing_getHandleSize(&smoothInitArgs));

         if (!_smoothHandle) {
            errorCtx.setMemoryError("ParametricBiquadCascade constructor",
                                    "failed to allocate cascadeBiquadCoeffSmoothing handle");
         }
         else {
            // The padding columns of the ramp state rows are read by the vector ramp step: start them at 0
            (void) memset(_smoothState, 0, stateElems * sizeof(float));

            status = DSPLIB_cascadeBiquadCoeffSmoothing_init_checkParams(_smoothHandle.get(), &bufParamsSmoothState,
                                                                         &bufParamsSmoothOut, &smoothInitArgs);
            if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_init_checkParams")) {
               status = DSPLIB_cascadeBiquadCoeffSmoothing_init(_smoothHandle.get(), &bufParamsSmoothState,
                                                                &bufParamsSmoothOut, &smoothInitArgs);
               if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_init")) {
                  _setImpl  = &ParametricBiquadCascade::setDirectFormRamp;
                  _execImpl = &ParametricBiquadCascade::execDirectFormRamp;
               }
            }
         }
      }
   }
}

template <typename T>
bool ParametricBiquadCascade<T>::checkTunableParams(const ParametricBiquadCascadeTunableParams<T> &params,
                                                    const char                                    *funcName,
                                                    ErrorCtxt                                     &errorCtx) noexcept
{
   const size_t numDesigns = _numSets * _config.numStages;
   const double nyquist    = static_cast<double>(_config.sampleRate) / 2.0;

   if (params.bypassMode > 1U) {
      errorCtx.setInvalidParameterError(funcName, "bypassMode is out of range");
   }
   else if ((params.pFilterType == nullptr) || (params.pFreq == nullptr) || (params.pGain == nullptr) ||
            (params.pQ == nullptr)) {
      errorCtx.setNullPointerError(funcName, "pointer pFilterType, pFreq, pGain or pQ is null");
   }
   else {
      for (size_t i = 0U; (i < numDesigns) && errorCtx.isSuccess(); i++) {
         const int32_t type  = params.pFilterType[i];
         const double  freq  = static_cast<double>(params.pFreq[i]);
         const double  gain  = static_cast<double>(params.pGain[i]);
         const double  qFact = static_cast<double>(params.pQ[i]);

         const bool usesFreq = (type >= static_cast<int32_t>(ParametricBiquadFilterType::kButter1stLpf));
         const bool usesGain = (type == static_cast<int32_t>(ParametricBiquadFilterType::kGain)) ||
                               ((type >= static_cast<int32_t>(ParametricBiquadFilterType::kShelf2ndLow)) &&
                                (type <= static_cast<int32_t>(ParametricBiquadFilterType::kPeakEq))) ||
                               ((type >= static_cast<int32_t>(ParametricBiquadFilterType::kAsymShelf1stLow)) &&
                                (type <= static_cast<int32_t>(ParametricBiquadFilterType::kSymShelf1stHigh)));
         const bool usesQ = (type == static_cast<int32_t>(ParametricBiquadFilterType::kAllpass2nd)) ||
                            (type == static_cast<int32_t>(ParametricBiquadFilterType::kShelf2ndLowQ)) ||
                            (type == static_cast<int32_t>(ParametricBiquadFilterType::kShelf2ndHighQ)) ||
                            ((type >= static_cast<int32_t>(ParametricBiquadFilterType::kPeakEq)) &&
                             (type <= static_cast<int32_t>(ParametricBiquadFilterType::kBandpass))) ||
                            (type >= static_cast<int32_t>(ParametricBiquadFilterType::kVariableQLpf));

         if ((type < static_cast<int32_t>(ParametricBiquadFilterType::kBypass)) ||
             (type >= static_cast<int32_t>(ParametricBiquadFilterType::kNumTypes))) {
            errorCtx.setInvalidParameterError(funcName, "filter type is out of range");
         }
         else if (usesFreq && (!((freq > 0.0) && (freq < nyquist)))) {
            errorCtx.setInvalidParameterError(funcName, "freq is out of range");
         }
         else if (usesGain && (!std::isfinite(gain))) {
            errorCtx.setInvalidParameterError(funcName, "gain is out of range");
         }
         else if (usesQ && (!(qFact > 0.0))) {
            errorCtx.setInvalidParameterError(funcName, "Q is out of range");
         }
         else {
            /* Nothing to do here */
         }
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
void ParametricBiquadCascade<T>::designStage(int32_t filterType,
                                             double  freq,
                                             double  gain,
                                             double  qFactor,
                                             double *pStageBa) const noexcept
{
   constexpr double kPi           = 3.14159265358979323846;
   constexpr double kButterworthQ = 0.70710678118654752440;

   double b[3] = {1.0, 0.0, 0.0};
   double a[3] = {1.0, 0.0, 0.0};

   const double w0    = (2.0 * kPi * freq) / static_cast<double>(_config.sampleRate);
   const double cosW0 = cos(w0);
   const double sinW0 = sin(w0);
   const double k     = tan(w0 / 2.0);
   const double ampl  = pow(10.0, gain / 40.0); // square root of the linear gain
   const double linG  = ampl * ampl;
   double       alpha;
   double       sqrtA2alpha;
   double       b1s        = 0.0; // 1st order types: H(s) = (b1s * s + b0s) / (a1s * s + a0s), prewarped with k
   double       b0s        = 0.0;
   double       a1s        = 0.0;
   double       a0s        = 0.0;
   bool         firstOrder = false;

   switch (static_cast<ParametricBiquadFilterType>(filterType)) {
   case ParametricBiquadFilterType::kGain:
      b[0] = pow(10.0, gain / 20.0);
      break;
   case ParametricBiquadFilterType::kButter1stLpf:
   case ParametricBiquadFilterType::kBessel1stLpf:
      b1s        = 0.0;
      b0s        = 1.0;
      a1s        = 1.0;
      a0s        = 1.0;
      firstOrder = true;
      break;
   case ParametricBiquadFilterType::kButter1stHpf:
   case ParametricBiquadFilterType::kBessel1stHpf:
      b1s        = 1.0;
      b0s        = 0.0;
      a1s        = 1.0;
      a0s        = 1.0;
      firstOrder = true;
      break;
   case ParametricBiquadFilterType::kAllpass1st:
      b1s        = -1.0;
      b0s        = 1.0;
      a1s        = 1.0;
      a0s        = 1.0;
      firstOrder = true;
      break;
   case ParametricBiquadFilterType::kAsymShelf1stLow:
      b1s        = 1.0;
      b0s        = linG;
      a1s        = 1.0;
      a0s        = 1.0;
      firstOrder = true;
      break;
   case ParametricBiquadFilterType::kAsymShelf1stHigh:
      b1s        = linG;
      b0s        = 1.0;
      a1s        = 1.0;
      a0s        = 1.0;
      firstOrder = true;
      break;
   case ParametricBiquadFilterType::kSymShelf1stLow:
      b1s        = 1.0;
      b0s        = ampl;
      a1s        = 1.0;
      a0s        = 1.0 / ampl;
      firstOrder = true;
      break;
   case ParametricBiquadFilterType::kSymShelf1stHigh:
      b1s        = ampl;
      b0s        = 1.0;
      a1s        = 1.0 / ampl;
      a0s        = 1.0;
      firstOrder = true;
      break;
   case ParametricBiquadFilterType::kButter2ndLpf:
   case ParametricBiquadFilterType::kVariableQLpf:
      alpha = sinW0 /
              (2.0 * ((filterType == static_cast<int32_t>(ParametricBiquadFilterType::kButter2ndLpf)) ? kButterworthQ
                                                                                                      : qFactor));
      b[0] = (1.0 - cosW0) / 2.0;
      b[1] = 1.0 - cosW0;
      b[2] = (1.0 - cosW0) / 2.0;
      a[0] = 1.0 + alpha;
      a[1] = -2.0 * cosW0;
      a[2] = 1.0 - alpha;
      break;
   case ParametricBiquadFilterType::kButter2ndHpf:
   case ParametricBiquadFilterType::kVariableQHpf:
      alpha = sinW0 /
              (2.0 * ((filterType == static_cast<int32_t>(ParametricBiquadFilterType::kButter2ndHpf)) ? kButterworthQ
                                                                                                      : qFactor));
      b[0] = (1.0 + cosW0) / 2.0;
      b[1] = -(1.0 + cosW0);
      b[2] = (1.0 + cosW0) / 2.0;
      a[0] = 1.0 + alpha;
      a[1] = -2.0 * cosW0;
      a[2] = 1.0 - alpha;
      break;
   case ParametricBiquadFilterType::kAllpass2nd:
      alpha = sinW0 / (2.0 * qFactor);
      b[0]  = 1.0 - alpha;
      b[1]  = -2.0 * cosW0;
      b[2]  = 1.0 + alpha;
      a[0]  = 1.0 + alpha;
      a[1]  = -2.0 * cosW0;
      a[2]  = 1.0 - alpha;
      break;
   case ParametricBiquadFilterType::kShelf2ndLow:
   case ParametricBiquadFilterType::kShelf2ndLowQ:
      alpha =
          sinW0 / (2.0 * ((filterType == static_cast<int32_t>(ParametricBiquadFilterType::kShelf2ndLow)) ? kButterworthQ
                                                                                                         : qFactor));
      sqrtA2alpha = 2.0 * sqrt(ampl) * alpha;
      b[0]        = ampl * ((ampl + 1.0) - ((ampl - 1.0) * cosW0) + sqrtA2alpha);
      b[1]        = 2.0 * ampl * ((ampl - 1.0) - ((ampl + 1.0) * cosW0));
      b[2]        = ampl * ((ampl + 1.0) - ((ampl - 1.0) * cosW0) - sqrtA2alpha);
      a[0]        = (ampl + 1.0) + ((ampl - 1.0) * cosW0) + sqrtA2alpha;
      a[1]        = -2.0 * ((ampl - 1.0) + ((ampl + 1.0) * cosW0));
      a[2]        = (ampl + 1.0) + ((ampl - 1.0) * cosW0) - sqrtA2alpha;
      break;
   case ParametricBiquadFilterType::kShelf2ndHigh:
   case ParametricBiquadFilterType::kShelf2ndHighQ:
      alpha = sinW0 /
              (2.0 * ((filterType == static_cast<int32_t>(ParametricBiquadFilterType::kShelf2ndHigh)) ? kButterworthQ
                                                                                                      : qFactor));
      sqrtA2alpha = 2.0 * sqrt(ampl) * alpha;
      b[0]        = ampl * ((ampl + 1.0) + ((ampl - 1.0) * cosW0) + sqrtA2alpha);
      b[1]        = -2.0 * ampl * ((ampl - 1.0) + ((ampl + 1.0) * cosW0));
      b[2]        = ampl * ((ampl + 1.0) + ((ampl - 1.0) * cosW0) - sqrtA2alpha);
      a[0]        = (ampl + 1.0) - ((ampl - 1.0) * cosW0) + sqrtA2alpha;
      a[1]        = 2.0 * ((ampl - 1.0) - ((ampl + 1.0) * cosW0));
      a[2]        = (ampl + 1.0) - ((ampl - 1.0) * cosW0) - sqrtA2alpha;
      break;
   case ParametricBiquadFilterType::kPeakEq:
      alpha = sinW0 / (2.0 * qFactor);
      b[0]  = 1.0 + (alpha * ampl);
      b[1]  = -2.0 * cosW0;
      b[2]  = 1.0 - (alpha * ampl);
      a[0]  = 1.0 + (alpha / ampl);
      a[1]  = -2.0 * cosW0;
      a[2]  = 1.0 - (alpha / ampl);
      break;
   case ParametricBiquadFilterType::kNotch:
      alpha = sinW0 / (2.0 * qFactor);
      b[0]  = 1.0;
      b[1]  = -2.0 * cosW0;
      b[2]  = 1.0;
      a[0]  = 1.0 + alpha;
      a[1]  = -2.0 * cosW0;
      a[2]  = 1.0 - alpha;
      break;
   case ParametricBiquadFilterType::kBandpass:
      alpha = sinW0 / (2.0 * qFactor);
      b[0]  = alpha;
      b[1]  = 0.0;
      b[2]  = -alpha;
      a[0]  = 1.0 + alpha;
      a[1]  = -2.0 * cosW0;
      a[2]  = 1.0 - alpha;
      break;
   default: // ParametricBiquadFilterType::kBypass
      break;
   }

   if (firstOrder) {
      b[0] = b1s + (b0s * k);
      b[1] = (b0s * k) - b1s;
      a[0] = a1s + (a0s * k);
      a[1] = (a0s * k) - a1s;
   }

   pStageBa[0] = b[0] / a[0];
   pStageBa[1] = b[1] / a[0];
   pStageBa[2] = b[2] / a[0];
   pStageBa[3] = a[1] / a[0];
   pStageBa[4] = a[2] / a[0];
}

template <typename T> bool ParametricBiquadCascade<T>::isStageStable(const float *pStageBa) const noexcept
{
   bool isFinite = true;
   for (size_t c = 0U; c < static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS); c++) {
      isFinite = isFinite && std::isfinite(pStageBa[c]);
   }

   // Direct form [b0 b1 b2 a1 a2]: both poles inside the unit circle when |a2| < 1 and |a1| < 1 + a2
   const double a1 = static_cast<double>(pStageBa[3]);
   const double a2 = static_cast<double>(pStageBa[4]);

   // High precision filters with Gaa and Gab rounded to float, which can move a pole within about 3e-8 of z = 1 onto
   // the unit circle: check the poles of z^2 - 2 Gaa z + (Gaa^2 - Gab) as well. The direct forms filter with a1, a2.
   const double gaa         = static_cast<double>(static_cast<float>(-0.5 * a1));
   const double gab         = static_cast<double>(static_cast<float>(((0.25 * a1) * a1) - a2));
   const double hpA1        = -2.0 * gaa;
   const double hpA2        = (gaa * gaa) - gab;
   const bool   needHpPoles = (_config.biquadForm == kParametricBiquadFormHighPrecision);

   return isFinite && (std::fabs(a2) < 1.0) && (std::fabs(a1) < (1.0 + a2)) &&
          ((!needHpPoles) || ((std::fabs(hpA2) < 1.0) && (std::fabs(hpA1) < (1.0 + hpA2))));
}

template <typename T>
void ParametricBiquadCascade<T>::applyTunableParams(const ParametricBiquadCascadeTunableParams<T> &params,
                                                    const char                                    *funcName,
                                                    ErrorCtxt                                     &errorCtx) noexcept
{
   const size_t numStages  = _config.numStages;
   const size_t numDesigns = _numSets * numStages;
   const size_t numRaw     = static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS);
   double       stageBa[DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS];
   float        stageRaw[DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS];
   bool         isStable = true;

   // The kernels do not check the coefficients: every designed stage is checked before any is written, so an unstable
   // design is rejected here and leaves them as they are
   for (size_t i = 0U; i < numDesigns; i++) {
      designStage(params.pFilterType[i], static_cast<double>(params.pFreq[i]), static_cast<double>(params.pGain[i]),
                  static_cast<double>(params.pQ[i]), stageBa);
      for (size_t c = 0U; c < numRaw; c++) {
         stageRaw[c] = static_cast<float>(stageBa[c]);
      }
      isStable = isStable && isStageStable(stageRaw);
   }

   if (!isStable) {
      errorCtx.setInvalidParameterError(funcName, "a designed stage is not stable in float");
   }
   else {
      // Design [set][stage] goes to rows (stage * 5) + c, column set: packed in _rawCoeffs for set, or straight into
      // the coefficient buffer at its row pitch for a direct form without a ramp
      float       *pDst     = (_rawCoeffs != nullptr) ? _rawCoeffs : _coeffs;
      const size_t dstPitch = (_rawCoeffs != nullptr) ? _numSets : _coeffPitch;

      for (size_t setIdx = 0U; setIdx < _numSets; setIdx++) {
         for (size_t stageIdx = 0U; stageIdx < numStages; stageIdx++) {
            const size_t i = (setIdx * numStages) + stageIdx;
            designStage(params.pFilterType[i], static_cast<double>(params.pFreq[i]),
                        static_cast<double>(params.pGain[i]), static_cast<double>(params.pQ[i]), stageBa);
            for (size_t c = 0U; c < numRaw; c++) {
               pDst[(((stageIdx * numRaw) + c) * dstPitch) + setIdx] = static_cast<float>(stageBa[c]);
            }
         }
      }
      (this->*_setImpl)(errorCtx);
   }

   // Only an accepted design reaches the node's arrays: a rejected one leaves them unchanged
   if (errorCtx.isSuccess()) {
      if (params.pFilterType != _tunableParams.pFilterType) {
         (void) memcpy(_tunableParams.pFilterType, params.pFilterType, numDesigns * sizeof(int32_t));
      }
      if (params.pFreq != _tunableParams.pFreq) {
         (void) memcpy(_tunableParams.pFreq, params.pFreq, numDesigns * sizeof(float));
      }
      if (params.pGain != _tunableParams.pGain) {
         (void) memcpy(_tunableParams.pGain, params.pGain, numDesigns * sizeof(float));
      }
      if (params.pQ != _tunableParams.pQ) {
         (void) memcpy(_tunableParams.pQ, params.pQ, numDesigns * sizeof(float));
      }
      _tunableParams.bypassMode = params.bypassMode;
   }
}

template <typename T> void *ParametricBiquadCascade<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> void *ParametricBiquadCascade<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t ParametricBiquadCascade<T>::getNumInputs() const noexcept { return 1; }

template <typename T> size_t ParametricBiquadCascade<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void ParametricBiquadCascade<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addr.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addr.dst[0];
   }
}

template <typename T> void ParametricBiquadCascade<T>::bypassCopy() noexcept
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

template <typename T> void ParametricBiquadCascade<T>::setHighPrecision(ErrorCtxt &errorCtx) noexcept
{
   const DSPLIB_STATUS status = DSPLIB_cascadeBiquadHighPrecision_set(_handle.get(), _rawCoeffs, _coeffs);
   errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_set");
}

template <typename T> void ParametricBiquadCascade<T>::setDirectFormRamp(ErrorCtxt &errorCtx) noexcept
{
   const DSPLIB_STATUS status =
       DSPLIB_cascadeBiquadCoeffSmoothing_set(_smoothHandle.get(), _rawCoeffs, _smoothState, _coeffs);
   errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_set");
}

template <typename T> void ParametricBiquadCascade<T>::setDirectForm(ErrorCtxt &errorCtx) noexcept
{
   // applyTunableParams wrote the design straight into the coefficient buffer
   (void) errorCtx;
}

template <typename T> void ParametricBiquadCascade<T>::execHighPrecision() noexcept
{
   DSPLIB_cascadeBiquadHighPrecision_exec(_handle.get(), _in.pBuf, _coeffs, _state.pBuf, _out.pBuf);
}

template <typename T> void ParametricBiquadCascade<T>::execDirectFormRamp() noexcept
{
   DSPLIB_cascadeBiquadCoeffSmoothing_exec(_smoothHandle.get(), _smoothState, _coeffs);
   DSPLIB_cascadeBiquad_exec(_handle.get(), _in.pBuf, _coeffs, _state.pBuf, _out.pBuf);
}

template <typename T> void ParametricBiquadCascade<T>::execDirectForm() noexcept
{
   DSPLIB_cascadeBiquad_exec(_handle.get(), _in.pBuf, _coeffs, _state.pBuf, _out.pBuf);
}

template <typename T> void ParametricBiquadCascade<T>::exec() noexcept
{
   if (_tunableParams.bypassMode != 0U) {
      bypassCopy();
   }
   else {
      (this->*_execImpl)();
   }
}

template <typename T>
bool ParametricBiquadCascade<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   ParametricBiquadCascadeTunableParams<T> params     = _tunableParams;
   const size_t                            numDesigns = _numSets * _config.numStages;

   if (value == nullptr) {
      errorCtx.setNullPointerError("ParametricBiquadCascade::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<ParametricBiquadCascadeParamId>(paramId)) {
      case ParametricBiquadCascadeParamId::kBypass: {
         if (size < sizeof(params.bypassMode)) {
            errorCtx.setInvalidParameterError("ParametricBiquadCascade::setParams",
                                              "Value size smaller than expected for kBypass");
         }
         else {
            (void) memcpy(&params.bypassMode, value, sizeof(params.bypassMode));
         }
         break;
      }
      case ParametricBiquadCascadeParamId::kFilterType: {
         if (size < (numDesigns * sizeof(int32_t))) {
            errorCtx.setInvalidParameterError("ParametricBiquadCascade::setParams",
                                              "Value size smaller than expected for kFilterType");
         }
         else {
            params.pFilterType = static_cast<int32_t *>(value);
         }
         break;
      }
      case ParametricBiquadCascadeParamId::kFreq: {
         if (size < (numDesigns * sizeof(float))) {
            errorCtx.setInvalidParameterError("ParametricBiquadCascade::setParams",
                                              "Value size smaller than expected for kFreq");
         }
         else {
            params.pFreq = static_cast<float *>(value);
         }
         break;
      }
      case ParametricBiquadCascadeParamId::kGain: {
         if (size < (numDesigns * sizeof(float))) {
            errorCtx.setInvalidParameterError("ParametricBiquadCascade::setParams",
                                              "Value size smaller than expected for kGain");
         }
         else {
            params.pGain = static_cast<float *>(value);
         }
         break;
      }
      case ParametricBiquadCascadeParamId::kQ: {
         if (size < (numDesigns * sizeof(float))) {
            errorCtx.setInvalidParameterError("ParametricBiquadCascade::setParams",
                                              "Value size smaller than expected for kQ");
         }
         else {
            params.pQ = static_cast<float *>(value);
         }
         break;
      }
      case ParametricBiquadCascadeParamId::kAll: {
         if (size < sizeof(ParametricBiquadCascadeTunableParams<T>)) {
            errorCtx.setInvalidParameterError("ParametricBiquadCascade::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else {
            params = *static_cast<const ParametricBiquadCascadeTunableParams<T> *>(value);
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("ParametricBiquadCascade::setParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess() && checkTunableParams(params, "ParametricBiquadCascade::setParams", errorCtx)) {
      const bool isBypassOn = (_tunableParams.bypassMode == 0U) && (params.bypassMode != 0U);

      if (static_cast<ParametricBiquadCascadeParamId>(paramId) == ParametricBiquadCascadeParamId::kBypass) {
         _tunableParams.bypassMode = params.bypassMode;
      }
      else {
         applyTunableParams(params, "ParametricBiquadCascade::setParams", errorCtx);
      }

      // Bypass switched on: the filter restarts from a cleared state when it is switched off
      if (errorCtx.isSuccess() && isBypassOn) {
         cleanInternalBuffers();
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool ParametricBiquadCascade<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   const size_t numDesigns   = _numSets * _config.numStages;
   size_t       expectedSize = 0U;
   const void  *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("ParametricBiquadCascade::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<ParametricBiquadCascadeParamId>(paramId)) {
      case ParametricBiquadCascadeParamId::kBypass:
         expectedSize = sizeof(_tunableParams.bypassMode);
         pSrc         = &_tunableParams.bypassMode;
         break;
      case ParametricBiquadCascadeParamId::kFilterType:
         expectedSize = numDesigns * sizeof(int32_t);
         pSrc         = _tunableParams.pFilterType;
         break;
      case ParametricBiquadCascadeParamId::kFreq:
         expectedSize = numDesigns * sizeof(float);
         pSrc         = _tunableParams.pFreq;
         break;
      case ParametricBiquadCascadeParamId::kGain:
         expectedSize = numDesigns * sizeof(float);
         pSrc         = _tunableParams.pGain;
         break;
      case ParametricBiquadCascadeParamId::kQ:
         expectedSize = numDesigns * sizeof(float);
         pSrc         = _tunableParams.pQ;
         break;
      case ParametricBiquadCascadeParamId::kAll:
         expectedSize = sizeof(ParametricBiquadCascadeTunableParams<T>);
         break;
      default:
         errorCtx.setInvalidParameterError("ParametricBiquadCascade::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("ParametricBiquadCascade::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("ParametricBiquadCascade::getParams", "Value size smaller than expected");
      }
      else if (static_cast<ParametricBiquadCascadeParamId>(paramId) == ParametricBiquadCascadeParamId::kAll) {
         ParametricBiquadCascadeTunableParams<T> *pParams =
             static_cast<ParametricBiquadCascadeTunableParams<T> *>(value);
         if ((pParams->pFilterType == nullptr) || (pParams->pFreq == nullptr) || (pParams->pGain == nullptr) ||
             (pParams->pQ == nullptr)) {
            errorCtx.setNullPointerError("ParametricBiquadCascade::getParams",
                                         "pointer pFilterType, pFreq, pGain or pQ is null");
         }
         else {
            ParametricBiquadCascadeTunableParams<T> dst = *pParams;
            if (dst.pFilterType != _tunableParams.pFilterType) {
               (void) memcpy(dst.pFilterType, _tunableParams.pFilterType, numDesigns * sizeof(int32_t));
            }
            if (dst.pFreq != _tunableParams.pFreq) {
               (void) memcpy(dst.pFreq, _tunableParams.pFreq, numDesigns * sizeof(float));
            }
            if (dst.pGain != _tunableParams.pGain) {
               (void) memcpy(dst.pGain, _tunableParams.pGain, numDesigns * sizeof(float));
            }
            if (dst.pQ != _tunableParams.pQ) {
               (void) memcpy(dst.pQ, _tunableParams.pQ, numDesigns * sizeof(float));
            }
            dst.bypassMode = _tunableParams.bypassMode;
            *pParams       = dst;
         }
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

template <typename T>
size_t ParametricBiquadCascade<T>::calcRawCoeffsSize(size_t                               numChannels,
                                                     const ParametricBiquadCascadeConfig &config) noexcept
{
   const size_t numSets = config.enableNChCoeffs ? numChannels : 1U;
   size_t       size    = 0U;

   if ((config.biquadForm == kParametricBiquadFormHighPrecision) || (config.smoothingTime > 0.0f)) {
      size = config.numStages * static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS) * numSets;
   }

   return size;
}

template <typename T>
size_t ParametricBiquadCascade<T>::calcCoeffsSize(size_t                               numChannels,
                                                  const ParametricBiquadCascadeConfig &config) noexcept
{
   DSPLIB_bufParams2D_t bufParamsFilterCoeff{};
   DSPLIB_STATUS        status;

   if (config.biquadForm == kParametricBiquadFormHighPrecision) {
      status = DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc(
          static_cast<uint32_t>(DSPLIB_element_dType<T>::value), static_cast<uint32_t>(config.numStages),
          static_cast<uint32_t>(numChannels), config.enableNChCoeffs ? 1U : 0U, (config.smoothingTime > 0.0f) ? 1U : 0U,
          &bufParamsFilterCoeff);
   }
   else {
      status = DSPLIB_cascadeBiquad_get_coefficientsBufferDesc(static_cast<uint32_t>(DSPLIB_element_dType<T>::value),
                                                               static_cast<uint32_t>(config.numStages),
                                                               static_cast<uint32_t>(numChannels), config.biquadForm,
                                                               config.enableNChCoeffs ? 1U : 0U, &bufParamsFilterCoeff);
   }

   return (status == DSPLIB_SUCCESS) ? ((static_cast<size_t>(bufParamsFilterCoeff.dim_y) *
                                         static_cast<size_t>(bufParamsFilterCoeff.stride_y)) /
                                        sizeof(float))
                                     : 0U;
}

template <typename T>
size_t ParametricBiquadCascade<T>::calcRampStateSize(size_t                               numChannels,
                                                     const ParametricBiquadCascadeConfig &config) noexcept
{
   size_t size = 0U;

   if ((config.biquadForm != kParametricBiquadFormHighPrecision) && (config.smoothingTime > 0.0f)) {
      DSPLIB_bufParams2D_t bufParamsSmoothState{};

      const DSPLIB_STATUS status = DSPLIB_cascadeBiquadCoeffSmoothing_getStateBufferDesc(
          static_cast<uint32_t>(DSPLIB_element_dType<T>::value), static_cast<uint32_t>(config.numStages),
          static_cast<uint32_t>(numChannels), config.enableNChCoeffs ? 1U : 0U, &bufParamsSmoothState);

      if (status == DSPLIB_SUCCESS) {
         size = (static_cast<size_t>(bufParamsSmoothState.dim_y) * static_cast<size_t>(bufParamsSmoothState.stride_y)) /
                sizeof(float);
      }
   }

   return size;
}

template <typename T> void ParametricBiquadCascade<T>::cleanInternalBuffers() noexcept
{
   if (_state.pBuf != nullptr) {
      (void) memset(_state.pBuf, 0, _state.pitchBytes * _state.height);
   }
}

template class ParametricBiquadCascade<float>;

} // namespace DSPLIB
} // namespace TISP
