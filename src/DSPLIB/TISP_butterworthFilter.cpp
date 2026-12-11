// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_butterworth_gen.hpp"
#include "TISP_DSPLIB_common.hpp"
#include <TISP_butterworthFilter.hpp>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace DSPLIB {

// The design header is self-contained: its sizes and filter type codes must match the node's
static_assert(detail::kButterworthGenMaxStages == kButterworthMaxStages, "stage count differs from the design header");
static_assert(detail::kButterworthGenNumCoeffsPerStage == kButterworthNumCoeffsPerStage,
              "coefficients per stage differ from the design header");
static_assert(kButterworthNumCoeffsPerStage ==
                  static_cast<uint32_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS),
              "coefficients per stage differ from the kernels");
static_assert(detail::kButterworthGenLowPass == static_cast<uint32_t>(ButterworthFilterType::kLowPass),
              "low-pass code differs from the design header");
static_assert(detail::kButterworthGenHighPass == static_cast<uint32_t>(ButterworthFilterType::kHighPass),
              "high-pass code differs from the design header");

//! [DSPLIB_butterworthFilter constructor]

template <typename T>
ButterworthFilter<T>::ButterworthFilter(const TISP_BufDescList                  *pInputs,
                                        const TISP_BufDescList                  *pOutputs,
                                        const TISP_BufDescList                  *pStates,
                                        const ButterworthFilterConfig           *pConfig,
                                        const ButterworthFilterTunableParams<T> *pDefaultTunableParams,
                                        const char                              *nodeName,
                                        uint32_t                                 nodeId,
                                        ErrorCtxt                               &errorCtx)
    : _in{}, _out{}, _state{}, _config{}, _tunableParams{}, _coeffs(nullptr),
      _smoothState(nullptr), _setImpl{nullptr}, _execImpl{nullptr}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("ButterworthFilter constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("ButterworthFilter constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   // [0] filter state and [1] coefficients always; [2] ramp state for a direct form with smoothingTime > 0. Up to 3
   // are accepted; the ones the config does not use are ignored
   const bool   hasRamp      = (_config.biquadForm != kButterworthFormHighPrecision) && (_config.smoothingTime > 0.0F);
   const size_t minNumStates = hasRamp ? 3U : 2U;
   const size_t numStages    = static_cast<size_t>((_config.order + 1U) / 2U);
   const size_t stateRows    = (_config.biquadForm == static_cast<uint32_t>(DSPLIB_BIQUAD_DF1))
                                   ? static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF1)
                                   : static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS);

   // Buffer checks (skipped once an error is set): one input, one output, and minNumStates to 3 state buffers
   if (errorCtx.isSuccess() &&
       TISP_checkBufDescList<T>(pInputs, 1U, 1U, "ButterworthFilter constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "ButterworthFilter constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, minNumStates, 3U, "ButterworthFilter constructor (states)", errorCtx)) {
      _in    = pInputs->pDesc[0];
      _out   = pOutputs->pDesc[0];
      _state = pStates->pDesc[0];

      if ((_in.isInterleave != 1U) || (_out.isInterleave != 1U)) {
         errorCtx.setInvalidParameterError("ButterworthFilter constructor", "input and output must be interleaved");
      }
      else if ((_config.order < kButterworthMinOrder) || (_config.order > kButterworthMaxOrder)) {
         errorCtx.setInvalidParameterError("ButterworthFilter constructor", "order must be between 1 and 8");
      }
      else if (!(std::isfinite(_config.sampleRate) &&
                 (static_cast<double>(_config.sampleRate) >= (kButterworthMinCutoffHz / kButterworthMaxCutoffRatio)))) {
         // below this rate the range [kButterworthMinCutoffHz, kButterworthMaxCutoffRatio * sampleRate] is empty
         errorCtx.setInvalidParameterError("ButterworthFilter constructor",
                                           "sample rate must be finite and at least 1 / 0.49 Hz");
      }
      else if (!(_config.smoothingTime >= 0.0F)) {
         errorCtx.setInvalidParameterError("ButterworthFilter constructor", "smoothingTime is out of range");
      }
      else if ((_config.biquadForm < static_cast<uint32_t>(DSPLIB_BIQUAD_DF1)) ||
               (_config.biquadForm > kButterworthFormHighPrecision)) {
         errorCtx.setInvalidParameterError("ButterworthFilter constructor", "biquadForm is out of range");
      }
      else if ((_state.width != _in.width) || (_state.height != (numStages * stateRows))) {
         errorCtx.setInvalidParameterError("ButterworthFilter constructor",
                                           "state must have one column per channel and ceil(order / 2) x 2 rows "
                                           "(x 4 for DSPLIB_BIQUAD_DF1)");
      }
      else if ((pStates->pDesc[1].pitchBytes * pStates->pDesc[1].height) <
               (calcCoeffsSize(_in.width, _config) * sizeof(float))) {
         errorCtx.setInvalidParameterError("ButterworthFilter constructor",
                                           "state [1] is smaller than calcCoeffsSize(channels, config)");
      }
      else if (hasRamp && ((pStates->pDesc[2].pitchBytes * pStates->pDesc[2].height) <
                           (calcRampStateSize(_in.width, _config) * sizeof(float)))) {
         errorCtx.setInvalidParameterError("ButterworthFilter constructor",
                                           "state [2] is smaller than calcRampStateSize(channels, config)");
      }
      else {
         (void) checkTunableParams(_tunableParams, "ButterworthFilter constructor", errorCtx);
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "size=%zu,numChannels=%zu,order=%u,biquadForm=%u", _in.height, _in.width, _config.order,
                      _config.biquadForm);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      float smoothingCoeff = 1.0F;

      DSPLIB_STATUS status = DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff(
          _config.smoothingTime, _config.sampleRate, static_cast<uint32_t>(_in.height), &smoothingCoeff);

      if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff")) {
         _coeffs      = static_cast<float *>(pStates->pDesc[1].pBuf);
         _smoothState = hasRamp ? static_cast<float *>(pStates->pDesc[2].pBuf) : nullptr;

         if (_config.biquadForm == kButterworthFormHighPrecision) {
            initHighPrecision(smoothingCoeff, errorCtx);
         }
         else {
            initDirectForm(smoothingCoeff, errorCtx);
         }
      }

      // Load the default design without a ramp
      if (errorCtx.isSuccess()) {
         cleanInternalBuffers();
         applyTunableParams(_tunableParams, "ButterworthFilter constructor", errorCtx);
      }
   }
}

//! [DSPLIB_butterworthFilter constructor]

template <typename T> void ButterworthFilter<T>::initHighPrecision(float smoothingCoeff, ErrorCtxt &errorCtx) noexcept
{
   /****************************************************************************************/
   /* Initialize data structures required by DSPLIB_cascadeBiquadHighPrecision from DSPLIB */
   /****************************************************************************************/

   DSPLIB_cascadeBiquadHighPrecision_InitArgs kerInitArgs{};
   kerInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
   kerInitArgs.dataSize        = static_cast<uint32_t>(_in.height);
   kerInitArgs.numChannels     = static_cast<uint32_t>(_in.width);
   kerInitArgs.numStages       = (_config.order + 1U) / 2U;
   kerInitArgs.enableNChCoeffs = 0U;
   kerInitArgs.enableSmoothing = (_config.smoothingTime > 0.0F) ? 1U : 0U;
   kerInitArgs.smoothingCoeff  = smoothingCoeff;

   DSPLIB_bufParams2D_t bufParamsIn        = TISP_toDsplibBufParams2D<T>(_in);
   DSPLIB_bufParams2D_t bufParamsOut       = TISP_toDsplibBufParams2D<T>(_out);
   DSPLIB_bufParams2D_t bufParamsFilterVar = TISP_toDsplibBufParams2D<T>(_state);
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
         errorCtx.setMemoryError("ButterworthFilter constructor",
                                 "failed to allocate cascadeBiquadHighPrecision handle");
      }
      else {
         // The padding columns of the coefficient rows are read by the vector filter and ramp steps: start them at 0
         (void) memset(_coeffs, 0, coeffElems * sizeof(float));

         status = DSPLIB_cascadeBiquadHighPrecision_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsFilterCoeff,
                                                                     &bufParamsFilterVar, &bufParamsOut, &kerInitArgs);

         if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_init_checkParams")) {
            status = DSPLIB_cascadeBiquadHighPrecision_init(_handle.get(), &bufParamsIn, &bufParamsFilterCoeff,
                                                            &bufParamsFilterVar, &bufParamsOut, &kerInitArgs);
            if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_init")) {
               _setImpl  = &ButterworthFilter::setHighPrecision;
               _execImpl = &ButterworthFilter::execHighPrecision;
            }
         }
      }
   }
}

template <typename T> void ButterworthFilter<T>::initDirectForm(float smoothingCoeff, ErrorCtxt &errorCtx) noexcept
{
   /***************************************************************************/
   /* Initialize data structures required by DSPLIB_cascadeBiquad from DSPLIB */
   /***************************************************************************/

   DSPLIB_cascadeBiquad_InitArgs kerInitArgs{};
   kerInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
   kerInitArgs.dataSize        = static_cast<uint32_t>(_in.height);
   kerInitArgs.numChannels     = static_cast<uint32_t>(_in.width);
   kerInitArgs.numStages       = (_config.order + 1U) / 2U;
   kerInitArgs.enableNChCoeffs = 0U;
   kerInitArgs.biquadForm      = _config.biquadForm;

   DSPLIB_bufParams2D_t bufParamsIn        = TISP_toDsplibBufParams2D<T>(_in);
   DSPLIB_bufParams2D_t bufParamsOut       = TISP_toDsplibBufParams2D<T>(_out);
   DSPLIB_bufParams2D_t bufParamsFilterVar = TISP_toDsplibBufParams2D<T>(_state);
   DSPLIB_bufParams2D_t bufParamsFilterCoeff;

   DSPLIB_STATUS status = DSPLIB_cascadeBiquad_get_coefficientsBufferDesc(
       static_cast<uint32_t>(DSPLIB_element_dType<T>::value), kerInitArgs.numStages, kerInitArgs.numChannels,
       kerInitArgs.biquadForm, kerInitArgs.enableNChCoeffs, &bufParamsFilterCoeff);

   if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquad_get_coefficientsBufferDesc")) {
      const size_t coeffElems =
          (static_cast<size_t>(bufParamsFilterCoeff.dim_y) * static_cast<size_t>(bufParamsFilterCoeff.stride_y)) /
          sizeof(float);

      _handle = handleAllocator().allocate64ByteAligned<char>(DSPLIB_cascadeBiquad_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("ButterworthFilter constructor", "failed to allocate cascadeBiquad handle");
      }
      else {
         // The padding columns of the coefficient rows are read by the vector filter and ramp steps: start them at 0
         (void) memset(_coeffs, 0, coeffElems * sizeof(float));

         status = DSPLIB_cascadeBiquad_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsFilterCoeff,
                                                        &bufParamsFilterVar, &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquad_init_checkParams")) {
            status = DSPLIB_cascadeBiquad_init(_handle.get(), &bufParamsIn, &bufParamsFilterCoeff, &bufParamsFilterVar,
                                               &bufParamsOut, &kerInitArgs);
            if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquad_init")) {
               _setImpl  = &ButterworthFilter::setDirectForm;
               _execImpl = &ButterworthFilter::execDirectForm;
            }
         }
      }
   }

   /**************************************************************************************************/
   /* With smoothingTime > 0, DSPLIB_cascadeBiquadCoeffSmoothing ramps the direct-form coefficients */
   /**************************************************************************************************/

   if (errorCtx.isSuccess() && (_config.smoothingTime > 0.0F)) {
      DSPLIB_cascadeBiquadCoeffSmoothing_InitArgs smoothInitArgs{};
      smoothInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
      smoothInitArgs.numStages       = kerInitArgs.numStages;
      smoothInitArgs.numChannels     = kerInitArgs.numChannels;
      smoothInitArgs.enableNChCoeffs = kerInitArgs.enableNChCoeffs;
      smoothInitArgs.outFormat       = DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_OUT_DF;
      smoothInitArgs.smoothingCoeff  = smoothingCoeff;

      // The ramp writes rows (stage * 5) + c of the coefficient buffer: one row of single floats for a shared design
      DSPLIB_bufParams2D_t bufParamsSmoothOut = bufParamsFilterCoeff;
      bufParamsSmoothOut.dim_x                = 1U;
      bufParamsSmoothOut.dim_y                = kerInitArgs.numStages * DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_NUM_COEFS;
      bufParamsSmoothOut.stride_y             = static_cast<int32_t>(sizeof(float));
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
            errorCtx.setMemoryError("ButterworthFilter constructor",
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
                  _setImpl  = &ButterworthFilter::setDirectFormRamp;
                  _execImpl = &ButterworthFilter::execDirectFormRamp;
               }
            }
         }
      }
   }
}

template <typename T>
bool ButterworthFilter<T>::checkTunableParams(const ButterworthFilterTunableParams<T> &params,
                                              const char                              *funcName,
                                              ErrorCtxt                               &errorCtx) const noexcept
{
   const double cutoff    = static_cast<double>(params.cutoff);
   const double maxCutoff = kButterworthMaxCutoffRatio * static_cast<double>(_config.sampleRate);

   if (params.bypassMode > 1U) {
      errorCtx.setInvalidParameterError(funcName, "bypassMode is out of range");
   }
   else if (params.filterType > static_cast<uint32_t>(ButterworthFilterType::kAllPass)) {
      errorCtx.setInvalidParameterError(funcName, "filterType is out of range");
   }
   else if ((params.filterType == static_cast<uint32_t>(ButterworthFilterType::kAllPass)) &&
            ((_config.order % 2U) == 0U)) {
      errorCtx.setInvalidParameterError(funcName, "all-pass requires an odd order");
   }
   else if (!((cutoff >= kButterworthMinCutoffHz) && (cutoff <= maxCutoff))) {
      errorCtx.setInvalidParameterError(funcName, "cutoff is out of range");
   }
   else {
      /* Nothing to do here */
   }

   return errorCtx.isSuccess();
}

template <typename T> bool ButterworthFilter<T>::isDesignStable(const float *pDesign) const noexcept
{
   const uint32_t numStages   = (_config.order + 1U) / 2U;
   const bool     needHpPoles = (_config.biquadForm == kButterworthFormHighPrecision);
   bool           isStable    = true;

   for (uint32_t stage = 0U; stage < numStages; stage++) {
      const float *pStage = &pDesign[stage * kButterworthNumCoeffsPerStage];

      for (uint32_t c = 0U; c < kButterworthNumCoeffsPerStage; c++) {
         isStable = isStable && std::isfinite(pStage[c]);
      }

      // Direct form [b0 b1 b2 a1 a2]: both poles inside the unit circle when |a2| < 1 and |a1| < 1 + a2
      const double a1 = static_cast<double>(pStage[3]);
      const double a2 = static_cast<double>(pStage[4]);

      // High precision filters with Gaa and Gab rounded to float, which can move a pole within about 3e-8 of z = 1
      // onto the unit circle: check the poles of z^2 - 2 Gaa z + (Gaa^2 - Gab) as well. The direct forms use a1, a2.
      const double gaa  = static_cast<double>(static_cast<float>(-0.5 * a1));
      const double gab  = static_cast<double>(static_cast<float>(((0.25 * a1) * a1) - a2));
      const double hpA1 = -2.0 * gaa;
      const double hpA2 = (gaa * gaa) - gab;

      isStable = isStable && (std::fabs(a2) < 1.0) && (std::fabs(a1) < (1.0 + a2)) &&
                 ((!needHpPoles) || ((std::fabs(hpA2) < 1.0) && (std::fabs(hpA1) < (1.0 + hpA2))));
   }

   return isStable;
}

template <typename T>
void ButterworthFilter<T>::applyTunableParams(const ButterworthFilterTunableParams<T> &params,
                                              const char                              *funcName,
                                              ErrorCtxt                               &errorCtx) noexcept
{
   float design[kButterworthMaxStages * kButterworthNumCoeffsPerStage] = {};

   butterworthGen(_config.order, static_cast<double>(params.cutoff), static_cast<double>(_config.sampleRate),
                  params.filterType, design);

   // The kernels do not check the coefficients: an unstable design is rejected here and leaves them as they are
   if (!isDesignStable(design)) {
      errorCtx.setInvalidParameterError(funcName, "the design is not stable in float: the cutoff is too low for this "
                                                  "order and sample rate");
   }
   else {
      (this->*_setImpl)(design, errorCtx);
   }

   if (errorCtx.isSuccess()) {
      _tunableParams = params;
   }
}

template <typename T> void *ButterworthFilter<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> void *ButterworthFilter<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t ButterworthFilter<T>::getNumInputs() const noexcept { return 1; }

template <typename T> size_t ButterworthFilter<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void ButterworthFilter<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void ButterworthFilter<T>::bypassCopy() noexcept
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

template <typename T> void ButterworthFilter<T>::setHighPrecision(const float *pDesign, ErrorCtxt &errorCtx) noexcept
{
   const DSPLIB_STATUS status = DSPLIB_cascadeBiquadHighPrecision_set(_handle.get(), pDesign, _coeffs);
   errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_set");
}

template <typename T> void ButterworthFilter<T>::setDirectFormRamp(const float *pDesign, ErrorCtxt &errorCtx) noexcept
{
   const DSPLIB_STATUS status =
       DSPLIB_cascadeBiquadCoeffSmoothing_set(_smoothHandle.get(), pDesign, _smoothState, _coeffs);
   errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_set");
}

template <typename T> void ButterworthFilter<T>::setDirectForm(const float *pDesign, ErrorCtxt &errorCtx) noexcept
{
   // A shared design is one row of numStages * 5 coefficients, the layout of the design
   (void) errorCtx;
   (void) memcpy(_coeffs, pDesign,
                 static_cast<size_t>(((_config.order + 1U) / 2U) * kButterworthNumCoeffsPerStage) * sizeof(float));
}

template <typename T> void ButterworthFilter<T>::execHighPrecision() noexcept
{
   DSPLIB_cascadeBiquadHighPrecision_exec(_handle.get(), _in.pBuf, _coeffs, _state.pBuf, _out.pBuf);
}

template <typename T> void ButterworthFilter<T>::execDirectFormRamp() noexcept
{
   DSPLIB_cascadeBiquadCoeffSmoothing_exec(_smoothHandle.get(), _smoothState, _coeffs);
   DSPLIB_cascadeBiquad_exec(_handle.get(), _in.pBuf, _coeffs, _state.pBuf, _out.pBuf);
}

template <typename T> void ButterworthFilter<T>::execDirectForm() noexcept
{
   DSPLIB_cascadeBiquad_exec(_handle.get(), _in.pBuf, _coeffs, _state.pBuf, _out.pBuf);
}

template <typename T> void ButterworthFilter<T>::exec() noexcept
{
   if (_tunableParams.bypassMode != 0U) {
      bypassCopy();
   }
   else {
      (this->*_execImpl)();
   }
}

template <typename T>
bool ButterworthFilter<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   ButterworthFilterTunableParams<T> params = _tunableParams;

   if (value == nullptr) {
      errorCtx.setNullPointerError("ButterworthFilter::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<ButterworthFilterParamId>(paramId)) {
      case ButterworthFilterParamId::kBypass: {
         if (size < sizeof(params.bypassMode)) {
            errorCtx.setInvalidParameterError("ButterworthFilter::setParams",
                                              "Value size smaller than expected for kBypass");
         }
         else {
            (void) memcpy(&params.bypassMode, value, sizeof(params.bypassMode));
         }
         break;
      }
      case ButterworthFilterParamId::kCutoff: {
         if (size < sizeof(params.cutoff)) {
            errorCtx.setInvalidParameterError("ButterworthFilter::setParams",
                                              "Value size smaller than expected for kCutoff");
         }
         else {
            (void) memcpy(&params.cutoff, value, sizeof(params.cutoff));
         }
         break;
      }
      case ButterworthFilterParamId::kFilterType: {
         if (size < sizeof(params.filterType)) {
            errorCtx.setInvalidParameterError("ButterworthFilter::setParams",
                                              "Value size smaller than expected for kFilterType");
         }
         else {
            (void) memcpy(&params.filterType, value, sizeof(params.filterType));
         }
         break;
      }
      case ButterworthFilterParamId::kAll: {
         if (size < sizeof(ButterworthFilterTunableParams<T>)) {
            errorCtx.setInvalidParameterError("ButterworthFilter::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else {
            (void) memcpy(&params, value, sizeof(ButterworthFilterTunableParams<T>));
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("ButterworthFilter::setParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess() && checkTunableParams(params, "ButterworthFilter::setParams", errorCtx)) {
      const bool isBypassOn = (_tunableParams.bypassMode == 0U) && (params.bypassMode != 0U);

      // The filter state is kept, so the output follows the new design without a restart
      if (static_cast<ButterworthFilterParamId>(paramId) == ButterworthFilterParamId::kBypass) {
         _tunableParams.bypassMode = params.bypassMode;
      }
      else {
         applyTunableParams(params, "ButterworthFilter::setParams", errorCtx);
      }

      // Bypass switched on: the filter restarts from a cleared state when it is switched off
      if (errorCtx.isSuccess() && isBypassOn) {
         cleanInternalBuffers();
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool ButterworthFilter<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = 0U;
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("ButterworthFilter::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<ButterworthFilterParamId>(paramId)) {
      case ButterworthFilterParamId::kBypass:
         expectedSize = sizeof(_tunableParams.bypassMode);
         pSrc         = &_tunableParams.bypassMode;
         break;
      case ButterworthFilterParamId::kCutoff:
         expectedSize = sizeof(_tunableParams.cutoff);
         pSrc         = &_tunableParams.cutoff;
         break;
      case ButterworthFilterParamId::kFilterType:
         expectedSize = sizeof(_tunableParams.filterType);
         pSrc         = &_tunableParams.filterType;
         break;
      case ButterworthFilterParamId::kAll:
         expectedSize = sizeof(ButterworthFilterTunableParams<T>);
         pSrc         = &_tunableParams;
         break;
      default:
         errorCtx.setInvalidParameterError("ButterworthFilter::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("ButterworthFilter::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("ButterworthFilter::getParams", "Value size smaller than expected");
      }
      else {
         (void) memcpy(value, pSrc, expectedSize);
      }
      *size = expectedSize;
   }

   return errorCtx.isSuccess();
}

template <typename T>
size_t ButterworthFilter<T>::calcCoeffsSize(size_t numChannels, const ButterworthFilterConfig &config) noexcept
{
   DSPLIB_bufParams2D_t bufParamsFilterCoeff{};
   DSPLIB_STATUS        status;
   const uint32_t       numStages = (config.order + 1U) / 2U;

   if (config.biquadForm == kButterworthFormHighPrecision) {
      status = DSPLIB_cascadeBiquadHighPrecision_getCoeffBufferDesc(
          static_cast<uint32_t>(DSPLIB_element_dType<T>::value), numStages, static_cast<uint32_t>(numChannels), 0U,
          (config.smoothingTime > 0.0F) ? 1U : 0U, &bufParamsFilterCoeff);
   }
   else {
      status = DSPLIB_cascadeBiquad_get_coefficientsBufferDesc(static_cast<uint32_t>(DSPLIB_element_dType<T>::value),
                                                               numStages, static_cast<uint32_t>(numChannels),
                                                               config.biquadForm, 0U, &bufParamsFilterCoeff);
   }

   return (status == DSPLIB_SUCCESS) ? ((static_cast<size_t>(bufParamsFilterCoeff.dim_y) *
                                         static_cast<size_t>(bufParamsFilterCoeff.stride_y)) /
                                        sizeof(float))
                                     : 0U;
}

template <typename T>
size_t ButterworthFilter<T>::calcRampStateSize(size_t numChannels, const ButterworthFilterConfig &config) noexcept
{
   size_t size = 0U;

   if ((config.biquadForm != kButterworthFormHighPrecision) && (config.smoothingTime > 0.0F)) {
      DSPLIB_bufParams2D_t bufParamsSmoothState{};

      const DSPLIB_STATUS status = DSPLIB_cascadeBiquadCoeffSmoothing_getStateBufferDesc(
          static_cast<uint32_t>(DSPLIB_element_dType<T>::value), (config.order + 1U) / 2U,
          static_cast<uint32_t>(numChannels), 0U, &bufParamsSmoothState);

      if (status == DSPLIB_SUCCESS) {
         size = (static_cast<size_t>(bufParamsSmoothState.dim_y) * static_cast<size_t>(bufParamsSmoothState.stride_y)) /
                sizeof(float);
      }
   }

   return size;
}

template <typename T> void ButterworthFilter<T>::cleanInternalBuffers() noexcept
{
   if (_state.pBuf != nullptr) {
      (void) memset(_state.pBuf, 0, _state.pitchBytes * _state.height);
   }
}

template class ButterworthFilter<float>;

} // namespace DSPLIB
} // namespace TISP
