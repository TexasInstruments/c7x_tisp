// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_butterworth_gen.hpp"
#include "TISP_DSPLIB_common.hpp"
#include <TISP_linkwitzRileyFilter.hpp>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace DSPLIB {

namespace {
// Number of biquad stages of an order: twice the stages of the Butterworth filter of half the order
constexpr uint32_t linkwitzRileyNumStages(uint32_t order) noexcept { return 2U * ((order + 2U) / 4U); }
} // namespace

// The design header is self-contained: its sizes and filter type codes must match the node's
static_assert(detail::kButterworthGenMaxStages >= (kLinkwitzRileyMaxStages / 2U),
              "the design header cannot hold the Butterworth half of the highest order");
static_assert(linkwitzRileyNumStages(10U) == kLinkwitzRileyMaxStages, "stage count differs from the highest order");
static_assert(detail::kButterworthGenNumCoeffsPerStage ==
                  static_cast<uint32_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_RAW_COEFS),
              "coefficients per stage differ from the kernels");
static_assert(detail::kButterworthGenNumCoeffsPerStage ==
                  static_cast<uint32_t>(DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_NUM_COEFS),
              "coefficients per stage differ from the ramp kernel");
static_assert(detail::kButterworthGenLowPass == static_cast<uint32_t>(LinkwitzRileyFilterType::kLowPass),
              "low-pass code differs from the design header");
static_assert(detail::kButterworthGenHighPass == static_cast<uint32_t>(LinkwitzRileyFilterType::kHighPass),
              "high-pass code differs from the design header");

template <typename T>
LinkwitzRileyFilter<T>::LinkwitzRileyFilter(const TISP_BufDescList                    *pInputs,
                                            const TISP_BufDescList                    *pOutputs,
                                            const TISP_BufDescList                    *pStates,
                                            const LinkwitzRileyFilterConfig           *pConfig,
                                            const LinkwitzRileyFilterTunableParams<T> *pDefaultTunableParams,
                                            const char                                *nodeName,
                                            uint32_t                                   nodeId,
                                            ErrorCtxt                                 &errorCtx)
    : _in{}, _out{}, _state{}, _config{}, _tunableParams{}, _coeffs(nullptr), _smoothState(nullptr)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("LinkwitzRileyFilter constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("LinkwitzRileyFilter constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   // [0] filter state and [1] coefficients always; [2] ramp state for a direct form with smoothingTime > 0. Up to 3
   // are accepted; the ones the config does not use are ignored
   const uint32_t numStages = linkwitzRileyNumStages(_config.order);
   const bool     hasRamp   = (_config.biquadForm != kLinkwitzRileyFormHighPrecision) && (_config.smoothingTime > 0.0F);
   const size_t   minNumStates = hasRamp ? 3U : 2U;
   const size_t   stateRows    = (_config.biquadForm == static_cast<uint32_t>(DSPLIB_BIQUAD_DF1))
                                     ? static_cast<size_t>(DSPLIB_NUM_STATE_VARS_DF1)
                                     : static_cast<size_t>(DSPLIB_CASCADE_BIQUAD_HIGH_PRECISION_NUM_STATE_VARS);

   // Buffer checks (skipped once an error is set): one input, one output, and minNumStates to 3 state buffers
   if (errorCtx.isSuccess() &&
       TISP_checkBufDescList<T>(pInputs, 1U, 1U, "LinkwitzRileyFilter constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "LinkwitzRileyFilter constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, minNumStates, 3U, "LinkwitzRileyFilter constructor (states)", errorCtx)) {
      _in    = pInputs->pDesc[0];
      _out   = pOutputs->pDesc[0];
      _state = pStates->pDesc[0];

      if ((_in.isInterleave != 1U) || (_out.isInterleave != 1U)) {
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter constructor", "input and output must be interleaved");
      }
      else if ((_config.order != 2U) && (_config.order != 4U) && (_config.order != 6U) && (_config.order != 8U) &&
               (_config.order != 10U)) {
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter constructor", "order is out of range");
      }
      else if (!(std::isfinite(_config.sampleRate) && (static_cast<double>(_config.sampleRate) >=
                                                       (kLinkwitzRileyMinCutoffHz / kLinkwitzRileyMaxCutoffRatio)))) {
         // below this rate the range [kLinkwitzRileyMinCutoffHz, kLinkwitzRileyMaxCutoffRatio * sampleRate] is empty
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter constructor",
                                           "sample rate must be finite and at least 1 / 0.49 Hz");
      }
      else if (!(_config.smoothingTime >= 0.0F)) {
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter constructor", "smoothingTime is out of range");
      }
      else if ((_config.biquadForm < static_cast<uint32_t>(DSPLIB_BIQUAD_DF1)) ||
               (_config.biquadForm > kLinkwitzRileyFormHighPrecision)) {
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter constructor", "biquadForm is out of range");
      }
      else if ((_state.width != _in.width) || (_state.height != (static_cast<size_t>(numStages) * stateRows))) {
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter constructor",
                                           "state must have one column per channel and 2 x ceil(order / 4) x 2 rows "
                                           "(x 4 for DSPLIB_BIQUAD_DF1)");
      }
      else if ((pStates->pDesc[1].pitchBytes * pStates->pDesc[1].height) <
               (calcCoeffsSize(_in.width, _config) * sizeof(float))) {
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter constructor",
                                           "state [1] is smaller than calcCoeffsSize(channels, config)");
      }
      else if (hasRamp && ((pStates->pDesc[2].pitchBytes * pStates->pDesc[2].height) <
                           (calcRampStateSize(_in.width, _config) * sizeof(float)))) {
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter constructor",
                                           "state [2] is smaller than calcRampStateSize(channels, config)");
      }
      else {
         (void) checkTunableParams(_tunableParams, "LinkwitzRileyFilter constructor", errorCtx);
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "size=%zu,numChannels=%zu,order=%u,biquadForm=%u", _in.height, _in.width, _config.order,
                      _config.biquadForm);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      float smoothingCoeff = 1.0F;

      const DSPLIB_STATUS status = DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff(
          _config.smoothingTime, _config.sampleRate, static_cast<uint32_t>(_in.height), &smoothingCoeff);

      if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_calcSmoothingCoeff")) {
         _coeffs      = static_cast<float *>(pStates->pDesc[1].pBuf);                     // NOLINT(MISRA.PTR.ARITH)
         _smoothState = hasRamp ? static_cast<float *>(pStates->pDesc[2].pBuf) : nullptr; // NOLINT(MISRA.PTR.ARITH)

         if (_config.biquadForm == kLinkwitzRileyFormHighPrecision) {
            initHighPrecision(numStages, smoothingCoeff, errorCtx);
         }
         else {
            initDirectForm(numStages, smoothingCoeff, errorCtx);
         }
      }

      // Start from the default design, with no ramp
      if (errorCtx.isSuccess()) {
         cleanInternalBuffers();
         applyTunableParams(_tunableParams, "LinkwitzRileyFilter constructor", errorCtx);
      }
   }
}

template <typename T>
bool LinkwitzRileyFilter<T>::checkTunableParams(const LinkwitzRileyFilterTunableParams<T> &params,
                                                const char                                *funcName,
                                                ErrorCtxt                                 &errorCtx) const noexcept
{
   const double cutoff    = static_cast<double>(params.cutoff);
   const double maxCutoff = kLinkwitzRileyMaxCutoffRatio * static_cast<double>(_config.sampleRate);

   if (params.bypassMode > 1U) {
      errorCtx.setInvalidParameterError(funcName, "bypassMode is out of range");
   }
   else if (!((cutoff >= kLinkwitzRileyMinCutoffHz) && (cutoff <= maxCutoff))) {
      errorCtx.setInvalidParameterError(funcName, "cutoff is out of range");
   }
   else if (params.filterType > static_cast<uint32_t>(LinkwitzRileyFilterType::kAllPass)) {
      errorCtx.setInvalidParameterError(funcName, "filterType is out of range");
   }
   else {
      /* Nothing to do here */
   }

   return errorCtx.isSuccess();
}

template <typename T>
void LinkwitzRileyFilter<T>::applyTunableParams(const LinkwitzRileyFilterTunableParams<T> &params,
                                                const char                                *funcName,
                                                ErrorCtxt                                 &errorCtx) noexcept
{
   const uint32_t numStages = linkwitzRileyNumStages(_config.order);
   float          design[kLinkwitzRileyMaxStages * detail::kButterworthGenNumCoeffsPerStage] = {};
   const uint32_t halfCoeffs = (numStages / 2U) * detail::kButterworthGenNumCoeffsPerStage;
   DSPLIB_STATUS  status     = DSPLIB_SUCCESS;

   butterworthGen(_config.order / 2U, static_cast<double>(params.cutoff), static_cast<double>(_config.sampleRate),
                  params.filterType, design);

   // LP and HP run the Butterworth sections twice. AP runs once, then identity stages, so all types have the same
   // stage count and a type change can ramp.
   if ((params.filterType == detail::kButterworthGenLowPass) ||
       (params.filterType == detail::kButterworthGenHighPass)) {
      (void) memcpy(&design[halfCoeffs], design, static_cast<size_t>(halfCoeffs) * sizeof(float));
   }
   else {
      for (uint32_t c = halfCoeffs; c < (2U * halfCoeffs); c += detail::kButterworthGenNumCoeffsPerStage) {
         design[c] = 1.0F;
      }
   }

   // The kernels do not check the coefficients, so reject an unstable design here
   if (!isDesignStable(design)) {
      errorCtx.setInvalidParameterError(funcName, "the design is not stable in float: the cutoff is too low for this "
                                                  "order and sample rate");
   }
   else if (_config.biquadForm == kLinkwitzRileyFormHighPrecision) {
      status = DSPLIB_cascadeBiquadHighPrecision_set(_handle.get(), design, _coeffs);
      (void) errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_set");
   }
   else if (_smoothHandle) {
      status = DSPLIB_cascadeBiquadCoeffSmoothing_set(_smoothHandle.get(), design, _smoothState, _coeffs);
      (void) errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_set");
   }
   else {
      // One coefficient row shared by all channels
      (void) memcpy(_coeffs, design,
                    static_cast<size_t>(numStages * detail::kButterworthGenNumCoeffsPerStage) * sizeof(float));
   }

   if (errorCtx.isSuccess()) {
      _tunableParams = params;
   }
}

template <typename T> void *LinkwitzRileyFilter<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t LinkwitzRileyFilter<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *LinkwitzRileyFilter<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t LinkwitzRileyFilter<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void LinkwitzRileyFilter<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void LinkwitzRileyFilter<T>::bypassCopy() noexcept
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

template <typename T> void LinkwitzRileyFilter<T>::exec() noexcept
{
   if (_tunableParams.bypassMode != 0U) {
      bypassCopy();
   }
   else if (_config.biquadForm == kLinkwitzRileyFormHighPrecision) {
      DSPLIB_cascadeBiquadHighPrecision_exec(_handle.get(), _in.pBuf, _coeffs, _state.pBuf, _out.pBuf);
   }
   else {
      if (_smoothHandle) {
         DSPLIB_cascadeBiquadCoeffSmoothing_exec(_smoothHandle.get(), _smoothState, _coeffs);
      }
      DSPLIB_cascadeBiquad_exec(_handle.get(), _in.pBuf, _coeffs, _state.pBuf, _out.pBuf);
   }
}

template <typename T>
bool LinkwitzRileyFilter<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   LinkwitzRileyFilterTunableParams<T> params = _tunableParams;

   if (value == nullptr) {
      errorCtx.setNullPointerError("LinkwitzRileyFilter::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<LinkwitzRileyFilterParamId>(paramId)) {
      case LinkwitzRileyFilterParamId::kBypass: {
         if (size < sizeof(params.bypassMode)) {
            errorCtx.setInvalidParameterError("LinkwitzRileyFilter::setParams",
                                              "Value size smaller than expected for kBypass");
         }
         else {
            (void) memcpy(&params.bypassMode, value, sizeof(params.bypassMode));
         }
         break;
      }
      case LinkwitzRileyFilterParamId::kCutoff: {
         if (size < sizeof(params.cutoff)) {
            errorCtx.setInvalidParameterError("LinkwitzRileyFilter::setParams",
                                              "Value size smaller than expected for kCutoff");
         }
         else {
            (void) memcpy(&params.cutoff, value, sizeof(params.cutoff));
         }
         break;
      }
      case LinkwitzRileyFilterParamId::kFilterType: {
         if (size < sizeof(params.filterType)) {
            errorCtx.setInvalidParameterError("LinkwitzRileyFilter::setParams",
                                              "Value size smaller than expected for kFilterType");
         }
         else {
            (void) memcpy(&params.filterType, value, sizeof(params.filterType));
         }
         break;
      }
      case LinkwitzRileyFilterParamId::kAll: {
         if (size < sizeof(LinkwitzRileyFilterTunableParams<T>)) {
            errorCtx.setInvalidParameterError("LinkwitzRileyFilter::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else {
            (void) memcpy(&params, value, sizeof(LinkwitzRileyFilterTunableParams<T>));
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter::setParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess() && checkTunableParams(params, "LinkwitzRileyFilter::setParams", errorCtx)) {
      const bool isBypassOn = (_tunableParams.bypassMode == 0U) && (params.bypassMode != 0U);

      if (static_cast<LinkwitzRileyFilterParamId>(paramId) == LinkwitzRileyFilterParamId::kBypass) {
         // The node handles bypass, not the kernel
         _tunableParams.bypassMode = params.bypassMode;
      }
      else {
         applyTunableParams(params, "LinkwitzRileyFilter::setParams", errorCtx);
      }

      // Cleared only after a successful update, so the filter restarts from zero when bypass is switched off
      if (errorCtx.isSuccess() && isBypassOn) {
         cleanInternalBuffers();
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool LinkwitzRileyFilter<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   size_t      expectedSize = 0U;
   const void *pSrc         = nullptr;

   if (size == nullptr) {
      errorCtx.setNullPointerError("LinkwitzRileyFilter::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<LinkwitzRileyFilterParamId>(paramId)) {
      case LinkwitzRileyFilterParamId::kBypass:
         expectedSize = sizeof(_tunableParams.bypassMode);
         pSrc         = &_tunableParams.bypassMode;
         break;
      case LinkwitzRileyFilterParamId::kCutoff:
         expectedSize = sizeof(_tunableParams.cutoff);
         pSrc         = &_tunableParams.cutoff;
         break;
      case LinkwitzRileyFilterParamId::kFilterType:
         expectedSize = sizeof(_tunableParams.filterType);
         pSrc         = &_tunableParams.filterType;
         break;
      case LinkwitzRileyFilterParamId::kAll:
         expectedSize = sizeof(LinkwitzRileyFilterTunableParams<T>);
         pSrc         = &_tunableParams;
         break;
      default:
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter::getParams", "Invalid paramId");
         break;
      }
   }

   if (errorCtx.isSuccess()) {
      if (value == nullptr) {
         errorCtx.setNullPointerError("LinkwitzRileyFilter::getParams", "value pointer is null");
      }
      else if (*size < expectedSize) {
         errorCtx.setInvalidParameterError("LinkwitzRileyFilter::getParams", "Value size smaller than expected");
      }
      else {
         (void) memcpy(value, pSrc, expectedSize);
      }
      *size = expectedSize;
   }

   return errorCtx.isSuccess();
}

template <typename T> void LinkwitzRileyFilter<T>::cleanInternalBuffers() noexcept
{
   if (_state.pBuf != nullptr) {
      (void) memset(_state.pBuf, 0, _state.pitchBytes * _state.height);
   }
}

template <typename T> bool LinkwitzRileyFilter<T>::isDesignStable(const float *pDesign) const noexcept
{
   const uint32_t numStages   = linkwitzRileyNumStages(_config.order);
   const bool     needHpPoles = (_config.biquadForm == kLinkwitzRileyFormHighPrecision);
   bool           isStable    = true;

   for (uint32_t stage = 0U; stage < numStages; stage++) {
      const float *pStage = &pDesign[stage * detail::kButterworthGenNumCoeffsPerStage];

      for (uint32_t c = 0U; c < detail::kButterworthGenNumCoeffsPerStage; c++) {
         isStable = isStable && std::isfinite(pStage[c]);
      }

      // Stable when |a2| < 1 and |a1| < 1 + a2
      const double a1 = static_cast<double>(pStage[3]);
      const double a2 = static_cast<double>(pStage[4]);

      // High precision rounds Gaa and Gab to float, which can move a pole onto the unit circle: check them too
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
void LinkwitzRileyFilter<T>::initHighPrecision(uint32_t numStages, float smoothingCoeff, ErrorCtxt &errorCtx) noexcept
{
   DSPLIB_cascadeBiquadHighPrecision_InitArgs kerInitArgs{};
   kerInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
   kerInitArgs.dataSize        = static_cast<uint32_t>(_in.height);
   kerInitArgs.numChannels     = static_cast<uint32_t>(_in.width);
   kerInitArgs.numStages       = numStages;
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
      // The kernel reads its handle and coefficient rows with vector loads: both must be 64-byte aligned
      _handle =
          handleAllocator().allocate64ByteAligned<char>(DSPLIB_cascadeBiquadHighPrecision_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("LinkwitzRileyFilter constructor",
                                 "failed to allocate cascadeBiquadHighPrecision handle");
      }
      else {
         // The vector code reads the padding columns: start them at 0
         (void) memset(_coeffs, 0,
                       static_cast<size_t>(bufParamsFilterCoeff.dim_y) *
                           static_cast<size_t>(bufParamsFilterCoeff.stride_y));

         status = DSPLIB_cascadeBiquadHighPrecision_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsFilterCoeff,
                                                                     &bufParamsFilterVar, &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_init_checkParams")) {
            status = DSPLIB_cascadeBiquadHighPrecision_init(_handle.get(), &bufParamsIn, &bufParamsFilterCoeff,
                                                            &bufParamsFilterVar, &bufParamsOut, &kerInitArgs);
            (void) errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadHighPrecision_init");
         }
      }
   }
}

template <typename T>
void LinkwitzRileyFilter<T>::initDirectForm(uint32_t numStages, float smoothingCoeff, ErrorCtxt &errorCtx) noexcept
{
   DSPLIB_cascadeBiquad_InitArgs kerInitArgs{};
   kerInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
   kerInitArgs.dataSize        = static_cast<uint32_t>(_in.height);
   kerInitArgs.numChannels     = static_cast<uint32_t>(_in.width);
   kerInitArgs.numStages       = numStages;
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
      _handle = handleAllocator().allocate64ByteAligned<char>(DSPLIB_cascadeBiquad_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("LinkwitzRileyFilter constructor", "failed to allocate cascadeBiquad handle");
      }
      else {
         // The vector code reads the padding columns: start them at 0
         (void) memset(_coeffs, 0,
                       static_cast<size_t>(bufParamsFilterCoeff.dim_y) *
                           static_cast<size_t>(bufParamsFilterCoeff.stride_y));

         status = DSPLIB_cascadeBiquad_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsFilterCoeff,
                                                        &bufParamsFilterVar, &bufParamsOut, &kerInitArgs);
         if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquad_init_checkParams")) {
            status = DSPLIB_cascadeBiquad_init(_handle.get(), &bufParamsIn, &bufParamsFilterCoeff, &bufParamsFilterVar,
                                               &bufParamsOut, &kerInitArgs);
            (void) errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquad_init");
         }
      }
   }

   // With smoothing, DSPLIB_cascadeBiquadCoeffSmoothing ramps the coefficients
   if (errorCtx.isSuccess() && (_config.smoothingTime > 0.0F)) {
      DSPLIB_cascadeBiquadCoeffSmoothing_InitArgs smoothInitArgs{};
      smoothInitArgs.funcStyle       = DSPLIB_FUNCTION_OPTIMIZED;
      smoothInitArgs.numStages       = kerInitArgs.numStages;
      smoothInitArgs.numChannels     = kerInitArgs.numChannels;
      smoothInitArgs.enableNChCoeffs = kerInitArgs.enableNChCoeffs;
      smoothInitArgs.outFormat       = DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_OUT_DF;
      smoothInitArgs.smoothingCoeff  = smoothingCoeff;

      // A shared design is one coefficient per row
      DSPLIB_bufParams2D_t bufParamsSmoothOut = bufParamsFilterCoeff;
      bufParamsSmoothOut.dim_x                = 1U;
      bufParamsSmoothOut.dim_y                = kerInitArgs.numStages * DSPLIB_CASCADE_BIQUAD_COEFF_SMOOTHING_NUM_COEFS;
      bufParamsSmoothOut.stride_y             = static_cast<int32_t>(sizeof(float));
      DSPLIB_bufParams2D_t bufParamsSmoothState;

      status = DSPLIB_cascadeBiquadCoeffSmoothing_getStateBufferDesc(
          static_cast<uint32_t>(DSPLIB_element_dType<T>::value), smoothInitArgs.numStages, smoothInitArgs.numChannels,
          smoothInitArgs.enableNChCoeffs, &bufParamsSmoothState);

      if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_getStateBufferDesc")) {
         _smoothHandle = handleAllocator().allocate64ByteAligned<char>(
             DSPLIB_cascadeBiquadCoeffSmoothing_getHandleSize(&smoothInitArgs));

         if (!_smoothHandle) {
            errorCtx.setMemoryError("LinkwitzRileyFilter constructor",
                                    "failed to allocate cascadeBiquadCoeffSmoothing handle");
         }
         else {
            // The vector code reads the padding columns: start them at 0
            (void) memset(_smoothState, 0,
                          static_cast<size_t>(bufParamsSmoothState.dim_y) *
                              static_cast<size_t>(bufParamsSmoothState.stride_y));

            status = DSPLIB_cascadeBiquadCoeffSmoothing_init_checkParams(_smoothHandle.get(), &bufParamsSmoothState,
                                                                         &bufParamsSmoothOut, &smoothInitArgs);
            if (errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_init_checkParams")) {
               status = DSPLIB_cascadeBiquadCoeffSmoothing_init(_smoothHandle.get(), &bufParamsSmoothState,
                                                                &bufParamsSmoothOut, &smoothInitArgs);
               (void) errorCtx.remapXLIBError(status, "DSPLIB_cascadeBiquadCoeffSmoothing_init");
            }
         }
      }
   }
}

template <typename T>
size_t LinkwitzRileyFilter<T>::calcCoeffsSize(size_t numChannels, const LinkwitzRileyFilterConfig &config) noexcept
{
   DSPLIB_bufParams2D_t bufParamsFilterCoeff{};
   DSPLIB_STATUS        status;
   const uint32_t       numStages = linkwitzRileyNumStages(config.order);

   if (config.biquadForm == kLinkwitzRileyFormHighPrecision) {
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
size_t LinkwitzRileyFilter<T>::calcRampStateSize(size_t numChannels, const LinkwitzRileyFilterConfig &config) noexcept
{
   size_t size = 0U;

   if ((config.biquadForm != kLinkwitzRileyFormHighPrecision) && (config.smoothingTime > 0.0F)) {
      DSPLIB_bufParams2D_t bufParamsSmoothState{};

      const DSPLIB_STATUS status = DSPLIB_cascadeBiquadCoeffSmoothing_getStateBufferDesc(
          static_cast<uint32_t>(DSPLIB_element_dType<T>::value), linkwitzRileyNumStages(config.order),
          static_cast<uint32_t>(numChannels), 0U, &bufParamsSmoothState);

      if (status == DSPLIB_SUCCESS) {
         size = (static_cast<size_t>(bufParamsSmoothState.dim_y) * static_cast<size_t>(bufParamsSmoothState.stride_y)) /
                sizeof(float);
      }
   }

   return size;
}

template class LinkwitzRileyFilter<float>;

} // namespace DSPLIB
} // namespace TISP
