// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_clippingDetector.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace AUDIOLIB {

template <typename T>
ClippingDetector<T>::ClippingDetector(const TISP_BufDescList                 *pInputs,
                                      const TISP_BufDescList                 *pOutputs,
                                      const ClippingDetectorConfig           *pConfig,
                                      const ClippingDetectorTunableParams<T> *pDefaultTunableParams,
                                      const char                             *nodeName,
                                      uint32_t                                nodeId,
                                      ErrorCtxt                              &errorCtx)
    : _in{}, _out{}, _config{}, _tunableParams{}, _numChannels{0}, _blockSize{0}, _offsetIn1{0}, _attackCoeff{1.0f},
      _releaseCoeff{1.0f}, _thresholdLinear{1.0f}, _holdFrames{0}, _execImpl{nullptr}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("ClippingDetector constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("ClippingDetector constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "ClippingDetector constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<int32_t>(pOutputs, 1U, 1U, "ClippingDetector constructor (outputs)", errorCtx)) {
      _in          = pInputs->pDesc[0];
      _out         = pOutputs->pDesc[0];
      _numChannels = (_in.isInterleave != 0U) ? _in.width : _in.height;
      _blockSize   = (_in.isInterleave != 0U) ? _in.height : _in.width;

      if ((_numChannels < 1U) || (_numChannels > 64U)) {
         errorCtx.setInvalidParameterError("ClippingDetector constructor", "input must hold 1 .. 64 channels");
      }
      else if (!(((_out.width == 1U) && (_out.height == _numChannels) && (_out.pitchBytes == sizeof(int32_t))) ||
                 ((_out.width == _numChannels) && (_out.height == 1U)))) {
         errorCtx.setInvalidParameterError("ClippingDetector constructor", "output must hold one value per channel");
      }
      else if ((_config.samplingRate < 1) || (_config.samplingRate > 192000)) {
         errorCtx.setInvalidParameterError("ClippingDetector constructor", "samplingRate is out of range");
      }
      else if ((_tunableParams.thresholdDb < -100.0f) || (_tunableParams.thresholdDb > 20.0f)) {
         errorCtx.setInvalidParameterError("ClippingDetector constructor", "thresholdDb is out of range");
      }
      else if ((_tunableParams.attackTime < 0.0f) || (_tunableParams.attackTime > 1.0f)) {
         errorCtx.setInvalidParameterError("ClippingDetector constructor", "attackTime is out of range");
      }
      else if ((_tunableParams.releaseTime < 0.0f) || (_tunableParams.releaseTime > 10.0f)) {
         errorCtx.setInvalidParameterError("ClippingDetector constructor", "releaseTime is out of range");
      }
      else if ((_tunableParams.holdTime < 0.0f) || (_tunableParams.holdTime > 10.0f)) {
         errorCtx.setInvalidParameterError("ClippingDetector constructor", "holdTime is out of range");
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

      DSPLIB_peakAbsoluteValue_InitArgs kerInitArgs;
      kerInitArgs.funcStyle = DSPLIB_FUNCTION_OPTIMIZED;

      const uint32_t handleSize_interleave = 2 * sizeof(__SE_TEMPLATE_v1) + sizeof(__SA_TEMPLATE_v1);
      const uint32_t handleSize_update     = 2 * sizeof(__SE_TEMPLATE_v1) + 2 * sizeof(__SA_TEMPLATE_v1);
      const size_t   stateSize = AUDIOLIB_ceilingDiv(_numChannels, 8U) * 8U * (sizeof(float) + sizeof(int32_t));

      _handleInterleave = make_unique_handle<char>(handleSize_interleave);
      _handleUpdate     = make_unique_handle<char>(handleSize_update);
      _peak             = make_unique_handle<T>(_numChannels);
      _state            = make_unique_handle<char>(stateSize);
      if (_in.isInterleave == 0U) {
         _handlePeakAbs = make_unique_handle<char>(DSPLIB_peakAbsoluteValue_getHandleSize(&kerInitArgs));
      }

      if (!_handleInterleave || !_handleUpdate || !_peak || !_state ||
          ((_in.isInterleave == 0U) && !_handlePeakAbs)) {
         errorCtx.setMemoryError("ClippingDetector constructor", "failed to allocate clippingDetector handles");
      }
      else if (_in.pBuf == _out.pBuf) {
         errorCtx.setInvalidParameterError("ClippingDetector constructor", "in-place operation is not supported");
      }
      else {
         AUDIOLIB_bufParams2D_t bufParamsIn = TISP_toAudiolibBufParams2D<T>(_in);

         (void) memset(_state.get(), 0, stateSize);
         TISP_clippingDetector_setCoeffs();
         errorCtx.remapXLIBError(TISP_clippingDetector_update_init(_handleUpdate.get()),
                                 "TISP_clippingDetector_update_init");

         if (_in.isInterleave != 0U) {
            errorCtx.remapXLIBError(TISP_clippingDetector_interleave_init(_handleInterleave.get(), &bufParamsIn),
                                    "TISP_clippingDetector_interleave_init");
            _execImpl = &ClippingDetector::_execInterleaved;
         }
         else {
            DSPLIB_bufParams2D_t bufParamsPeakIn;
            DSPLIB_bufParams2D_t bufParamsPeakOut;

            bufParamsPeakIn.data_type = AUDIOLIB_element_dType<T>::value;
            bufParamsPeakIn.dim_x     = static_cast<uint32_t>(_in.width);
            bufParamsPeakIn.dim_y     = static_cast<uint32_t>(_in.height);
            bufParamsPeakIn.stride_y  = static_cast<int32_t>(_in.pitchBytes);

            bufParamsPeakOut.data_type = AUDIOLIB_element_dType<T>::value;
            bufParamsPeakOut.dim_x     = static_cast<uint32_t>(_numChannels);
            bufParamsPeakOut.dim_y     = static_cast<uint32_t>(1);
            bufParamsPeakOut.stride_y  = static_cast<int32_t>(_numChannels * sizeof(T));

            DSPLIB_STATUS status = DSPLIB_peakAbsoluteValue_init_checkParams(_handlePeakAbs.get(), &bufParamsPeakIn,
                                                                             &bufParamsPeakOut, &kerInitArgs);
            if (errorCtx.remapXLIBError(status, "DSPLIB_peakAbsoluteValue_init_checkParams")) {
               status = DSPLIB_peakAbsoluteValue_init(_handlePeakAbs.get(), &bufParamsPeakIn, &bufParamsPeakOut,
                                                      &kerInitArgs);
               errorCtx.remapXLIBError(status, "DSPLIB_peakAbsoluteValue_init");
            }
            _execImpl = &ClippingDetector::_execNonInterleaved;
         }
      }
   }
}

template <typename T> void ClippingDetector<T>::TISP_clippingDetector_setCoeffs() noexcept
{
   // Each time is converted to ms once in float; exp is taken in double on a float argument and rounded once, so the
   // coefficients have the same bits on the target, the host and the Python model.
   const float samplingRate = static_cast<float>(_config.samplingRate);
   const float blockSize    = static_cast<float>(_blockSize);
   const float attackMs     = _tunableParams.attackTime * 1000.0f;
   const float releaseMs    = _tunableParams.releaseTime * 1000.0f;
   const float holdMs       = _tunableParams.holdTime * 1000.0f;

   // a time shorter than 100 frames' worth of milliseconds gives coefficient 1: one step reaches the peak
   _attackCoeff = 1.0f;
   if (!((attackMs * samplingRate) < (100.0f * blockSize))) {
      _attackCoeff = 1.0f - static_cast<float>(std::exp(static_cast<double>(-1000.0f / (attackMs * (samplingRate / blockSize)))));
   }
   _releaseCoeff = 1.0f;
   if (!((releaseMs * samplingRate) < (100.0f * blockSize))) {
      _releaseCoeff = 1.0f - static_cast<float>(std::exp(static_cast<double>(-1000.0f / (releaseMs * (samplingRate / blockSize)))));
   }
   _thresholdLinear = static_cast<float>(std::exp(static_cast<double>(_tunableParams.thresholdDb * 0.115129255f)));
   _holdFrames      = static_cast<int32_t>(std::ceil((static_cast<double>(holdMs) * static_cast<double>(samplingRate)) /
                                                     (static_cast<double>(blockSize) * 1000.0)));
}

template <typename T>
int32_t ClippingDetector<T>::TISP_clippingDetector_interleave_init(void *handle, AUDIOLIB_bufParams2D_t *bufParamsIn)
{
   int32_t          status    = 0;
   __SE_TEMPLATE_v1 se0Params = __gen_SE_TEMPLATE_v1();
   __SE_TEMPLATE_v1 se1Params = __gen_SE_TEMPLATE_v1();
   __SA_TEMPLATE_v1 sa0Params = __gen_SA_TEMPLATE_v1();

   using vec           = typename c7x::make_full_vector<T>::type;
   size_t elementCount = c7x::element_count_of<vec>::value;

   // One vector holds one sample of a group of channels: all samples of a group, then the next group; DECDIM
   // zero-fills the lanes past the last channel. SE0 reads the first half of the frame and SE1 the second half,
   // ceil(N/2) samples each; for an odd N the middle sample is read by both (a maximum does not change).
   uint32_t numSamples = static_cast<uint32_t>(bufParamsIn->dim_y);
   int32_t  stride     = static_cast<int32_t>(bufParamsIn->stride_y / AUDIOLIB_sizeof(bufParamsIn->data_type));

   se0Params.DIMFMT  = __SE_DIMFMT_3D;
   se0Params.VECLEN  = c7x::se_veclen<vec>::value;
   se0Params.ELETYPE = c7x::se_eletype<vec>::value;

   se0Params.ICNT0 = static_cast<uint32_t>(elementCount);
   se0Params.DIM1  = stride;
   se0Params.ICNT1 = (numSamples + 1U) / 2U;
   se0Params.DIM2  = static_cast<int32_t>(elementCount);
   se0Params.ICNT2 = static_cast<uint32_t>(AUDIOLIB_ceilingDiv(bufParamsIn->dim_x, elementCount));

   se0Params.DECDIM1       = __SE_DECDIM_DIM2;
   se0Params.DECDIM1_WIDTH = static_cast<uint32_t>(bufParamsIn->dim_x);

   se1Params = se0Params;

   // One peak per channel
   sa0Params.DIMFMT = __SA_DIMFMT_1D;
   sa0Params.VECLEN = c7x::sa_veclen<vec>::value;
   sa0Params.ICNT0  = static_cast<uint32_t>(bufParamsIn->dim_x);

   _offsetIn1 = static_cast<size_t>(numSamples / 2U) * static_cast<size_t>(stride);

   // Store parameters to handle: SE0, SE1, SA0
   uint8_t *handle_interleave                 = static_cast<uint8_t *>(handle);
   *(static_cast<__SE_TEMPLATE_v1 *>(handle)) = se0Params;
   *(static_cast<__SE_TEMPLATE_v1 *>(static_cast<void *>(handle_interleave + sizeof(__SE_TEMPLATE_v1)))) = se1Params;
   *(static_cast<__SA_TEMPLATE_v1 *>(static_cast<void *>(handle_interleave + 2 * sizeof(__SE_TEMPLATE_v1)))) =
       sa0Params;

   return status;
}

template <typename T> int32_t ClippingDetector<T>::TISP_clippingDetector_update_init(void *handle)
{
   int32_t          status    = 0;
   __SE_TEMPLATE_v1 se0Params = __gen_SE_TEMPLATE_v1();
   __SE_TEMPLATE_v1 se1Params = __gen_SE_TEMPLATE_v1();
   __SA_TEMPLATE_v1 sa0Params = __gen_SA_TEMPLATE_v1();
   __SA_TEMPLATE_v1 sa1Params = __gen_SA_TEMPLATE_v1();

   using vec           = typename c7x::make_full_vector<float>::type;
   size_t elementCount = c7x::element_count_of<vec>::value;
   size_t numBlocks    = AUDIOLIB_ceilingDiv(_numChannels, elementCount);

   // Fetch the peaks with SE0; the lanes past the last channel are zero-filled
   se0Params.DIMFMT  = __SE_DIMFMT_1D;
   se0Params.VECLEN  = c7x::se_veclen<vec>::value;
   se0Params.ELETYPE = c7x::se_eletype<vec>::value;
   se0Params.ICNT0   = static_cast<uint32_t>(_numChannels);

   // Fetch the state with SE1: per group of channels one vector of envelopes, then one of hold counts
   se1Params        = se0Params;
   se1Params.ICNT0  = static_cast<uint32_t>(2U * numBlocks * elementCount);

   // Store the flags with SA0 (one per channel) and the state with SA1 (same layout as SE1)
   sa0Params.DIMFMT = __SA_DIMFMT_1D;
   sa0Params.VECLEN = c7x::sa_veclen<vec>::value;
   sa0Params.ICNT0  = static_cast<uint32_t>(_numChannels);

   sa1Params       = sa0Params;
   sa1Params.ICNT0 = static_cast<uint32_t>(2U * numBlocks * elementCount);

   // Store parameters to handle: SE0, SE1, SA0, SA1
   uint8_t *handle_update                     = static_cast<uint8_t *>(handle);
   *(static_cast<__SE_TEMPLATE_v1 *>(handle)) = se0Params;
   *(static_cast<__SE_TEMPLATE_v1 *>(static_cast<void *>(handle_update + sizeof(__SE_TEMPLATE_v1)))) = se1Params;
   *(static_cast<__SA_TEMPLATE_v1 *>(static_cast<void *>(handle_update + 2 * sizeof(__SE_TEMPLATE_v1)))) = sa0Params;
   *(static_cast<__SA_TEMPLATE_v1 *>(
       static_cast<void *>(handle_update + 2 * sizeof(__SE_TEMPLATE_v1) + sizeof(__SA_TEMPLATE_v1)))) = sa1Params;

   return status;
}

// |x| as an unsigned bit pattern (sign bit cleared): non-negative IEEE values order like their bit patterns, so an
// integer maximum gives the peak; it runs on 4 units (.C2 .L2 .M2 .S2) where the float __abs runs on .L/.S only.
// NaN patterns order above +Inf.
__INLINE_FUNC(TISP_clippingDetector_absBits)
template <typename T>
inline c7x::uint_vec ClippingDetector<T>::TISP_clippingDetector_absBits(c7x::float_vec inVec) noexcept
{
   return c7x::reinterpret<c7x::uint_vec>(inVec) & (c7x::uint_vec) 0x7FFFFFFFu; // NOLINT(MISRA.C_CAST)
}

__INLINE_FUNC(TISP_clippingDetector_interleave_exec)
template <typename T> inline void ClippingDetector<T>::TISP_clippingDetector_interleave_exec(void *handle, T *pIn, T *pOut)
{
   // Extract SE/SA params
   uint8_t         *handle_interleave = static_cast<uint8_t *>(handle);
   __SE_TEMPLATE_v1 se0Params         = *(static_cast<__SE_TEMPLATE_v1 *>(handle));
   __SE_TEMPLATE_v1 se1Params =
       *(static_cast<__SE_TEMPLATE_v1 *>(static_cast<void *>(handle_interleave + sizeof(__SE_TEMPLATE_v1))));
   __SA_TEMPLATE_v1 sa0Params =
       *(static_cast<__SA_TEMPLATE_v1 *>(static_cast<void *>(handle_interleave + 2 * sizeof(__SE_TEMPLATE_v1))));

   using vec             = typename c7x::make_full_vector<T>::type;
   uint32_t elementCount = c7x::element_count_of<vec>::value;

   uint32_t numBlocks = static_cast<uint32_t>(AUDIOLIB_ceilingDiv(this->_numChannels, elementCount));
   uint32_t halfSize  = static_cast<uint32_t>((this->_blockSize + 1U) / 2U);

   T *pInLocal  = pIn;
   T *pOutLocal = pOut;

   // Open SE/SA
   __SE0_OPEN(pInLocal, se0Params);
   __SE1_OPEN(pInLocal + this->_offsetIn1, se1Params);
   __SA0_OPEN(sa0Params);

   // Iterate through channel blocks
   for (uint32_t ch = 0; ch < numBlocks; ch++) {
      // the first sample of each half starts its running maximum: no reset of the maximum inside the loop
      auto vPeak0 = TISP_clippingDetector_absBits(c7x::strm_eng<0, vec>::get_adv());
      auto vPeak1 = TISP_clippingDetector_absBits(c7x::strm_eng<1, vec>::get_adv());

      /* ii = 1 cycle per 2 vectors (one from SE0, one from SE1) = 0.5 cycles per vector, C7504 and C7524 (from the
       * compiled .asm); resource bound 1 (two masks and two maxima on four units). Four maxima over quarters also ran
       * at 0.5 cycles per vector (ii 2 per 4 vectors) but took one more execute packet per group of channels outside
       * the loop. The float __abs + __max form ran at 1 cycle per vector (__abs on .L/.S only). */
#pragma MUST_ITERATE(0, , 1)
      for (uint32_t n = 1; n < halfSize; n++) {
         vPeak0 = __max(vPeak0, TISP_clippingDetector_absBits(c7x::strm_eng<0, vec>::get_adv()));
         vPeak1 = __max(vPeak1, TISP_clippingDetector_absBits(c7x::strm_eng<1, vec>::get_adv()));
      }

      __vpred vPred = c7x::strm_agen<0, vec>::get_vpred();
      vec    *vAddr = c7x::strm_agen<0, vec>::get_adv(pOutLocal);
      __vstore_pred(vPred, vAddr, c7x::reinterpret<vec>(__max(vPeak0, vPeak1)));
   }

   // Close SE/SA
   __SE0_CLOSE();
   __SE1_CLOSE();
   __SA0_CLOSE();

   return;
}

__INLINE_FUNC(TISP_clippingDetector_update_exec)
template <typename T>
inline void ClippingDetector<T>::TISP_clippingDetector_update_exec(void *handle, float *pPeak, int32_t *pOut)
{
   // Extract SE/SA params
   uint8_t         *handle_update = static_cast<uint8_t *>(handle);
   __SE_TEMPLATE_v1 se0Params     = *(static_cast<__SE_TEMPLATE_v1 *>(handle));
   __SE_TEMPLATE_v1 se1Params =
       *(static_cast<__SE_TEMPLATE_v1 *>(static_cast<void *>(handle_update + sizeof(__SE_TEMPLATE_v1))));
   __SA_TEMPLATE_v1 sa0Params =
       *(static_cast<__SA_TEMPLATE_v1 *>(static_cast<void *>(handle_update + 2 * sizeof(__SE_TEMPLATE_v1))));
   __SA_TEMPLATE_v1 sa1Params = *(static_cast<__SA_TEMPLATE_v1 *>(
       static_cast<void *>(handle_update + 2 * sizeof(__SE_TEMPLATE_v1) + sizeof(__SA_TEMPLATE_v1))));

   using vec             = typename c7x::make_full_vector<float>::type;
   using vecInt          = typename c7x::make_full_vector<int32_t>::type;
   using vecBits         = typename c7x::make_full_vector<uint32_t>::type;
   uint32_t elementCount = c7x::element_count_of<vec>::value;

   uint32_t numBlocks = static_cast<uint32_t>(AUDIOLIB_ceilingDiv(this->_numChannels, elementCount));

   // Assign local buffer addresses: the state holds float envelopes and int32 hold counts
   float   *pStateLocal    = static_cast<float *>(static_cast<void *>(this->_state.get()));
   int32_t *pStateIntLocal = static_cast<int32_t *>(static_cast<void *>(this->_state.get()));
   int32_t *pOutLocal      = pOut;

   // Define constant vectors
   vec    vAttackCoeff          = (vec) this->_attackCoeff;           // NOLINT(MISRA.C_CAST)
   vec    vReleaseCoeff         = (vec) this->_releaseCoeff;          // NOLINT(MISRA.C_CAST)
   vec    vOneMinusAttackCoeff  = (vec) (1.0f - this->_attackCoeff);  // NOLINT(MISRA.C_CAST)
   vec    vOneMinusReleaseCoeff = (vec) (1.0f - this->_releaseCoeff); // NOLINT(MISRA.C_CAST)
   vec    vThreshold            = (vec) this->_thresholdLinear;       // NOLINT(MISRA.C_CAST)
   vecBits vPeakLimitBits       = (vecBits) 0x7E800000u;              // NOLINT(MISRA.C_CAST) 2^126 as a bit pattern
   vecInt vHoldFrames           = (vecInt) this->_holdFrames;         // NOLINT(MISRA.C_CAST)
   vecInt vZero                 = (vecInt) 0;                         // NOLINT(MISRA.C_CAST)
   vecInt vOne                  = (vecInt) 1;                         // NOLINT(MISRA.C_CAST)

   // Open SE/SA
   __SE0_OPEN(pPeak, se0Params);
   __SE1_OPEN(pStateLocal, se1Params);
   __SA0_OPEN(sa0Params);
   __SA1_OPEN(sa1Params);

   /* ii = 5 cycles per 8 channels, C7504 and C7524 (from the compiled .asm); resource bound 5.
    * Runs ceil(channels / 8) <= 8 times per frame. The state is read through SE1 and written through SA1: with SA
    * addresses for both the load and the store the loop-carried bound was 19. */
#pragma MUST_ITERATE(1, 8, 1)
   for (uint32_t ch = 0; ch < numBlocks; ch++) {
      // the peaks are non-negative, so their bit patterns order like their values and NaN patterns order above
      // +Inf: one unsigned minimum clamps +Inf and NaN to 2^126 (they count as clipping, the envelope stays finite)
      vec    vPeak      = c7x::reinterpret<vec>(__min(c7x::strm_eng<0, vecBits>::get_adv(), vPeakLimitBits)); // SE0
      vec    vEnvelope  = c7x::strm_eng<1, vec>::get_adv();                    // SE1
      vecInt vHoldCount = c7x::strm_eng<1, vecInt>::get_adv();                 // SE1

      // one attack/release step towards the peak
      __vpred cmpAttack = __cmp_lt_pred(vEnvelope, vPeak);
      vec     vCoeff    = __select(cmpAttack, vAttackCoeff, vReleaseCoeff);
      vec     vOneMinus = __select(cmpAttack, vOneMinusAttackCoeff, vOneMinusReleaseCoeff);
      vec     vNext     = (vPeak * vCoeff) + (vEnvelope * vOneMinus);

      // a step that rounds back to the old envelope has stalled short of the peak: land on the peak
      vNext = __select(__cmp_eq_pred(vNext, vEnvelope), vPeak, vNext);

      // clipping while the envelope reaches the threshold or the hold of the last such frame runs
      __vpred cmpRaised  = __cmp_le_pred(vThreshold, vNext);
      vecInt  vFlags     = __select(cmpRaised, vOne, vZero) | __select(__cmp_lt_pred(vZero, vHoldCount), vOne, vZero);
      vecInt  vNextCount = __select(cmpRaised, vHoldFrames, __max(vHoldCount - vOne, vZero));

      __vpred vPredEnvelope = c7x::strm_agen<1, vec>::get_vpred();
      vec    *vAddrEnvelope = c7x::strm_agen<1, vec>::get_adv(pStateLocal);
      __vstore_pred(vPredEnvelope, vAddrEnvelope, vNext);

      __vpred vPredHoldCount = c7x::strm_agen<1, vecInt>::get_vpred();
      vecInt *vAddrHoldCount = c7x::strm_agen<1, vecInt>::get_adv(pStateIntLocal);
      __vstore_pred(vPredHoldCount, vAddrHoldCount, vNextCount);

      __vpred vPredOut = c7x::strm_agen<0, vecInt>::get_vpred();
      vecInt *vAddrOut = c7x::strm_agen<0, vecInt>::get_adv(pOutLocal);
      __vstore_pred(vPredOut, vAddrOut, vFlags);
   }

   // Close SE/SA
   __SE0_CLOSE();
   __SE1_CLOSE();
   __SA0_CLOSE();
   __SA1_CLOSE();

   return;
}

template <typename T> void ClippingDetector<T>::_execNonInterleaved() noexcept
{
   DSPLIB_peakAbsoluteValue_exec(_handlePeakAbs.get(), _in.pBuf, _peak.get());
   TISP_clippingDetector_update_exec(_handleUpdate.get(), _peak.get(), static_cast<int32_t *>(_out.pBuf));
}

template <typename T> void ClippingDetector<T>::_execInterleaved() noexcept
{
   TISP_clippingDetector_interleave_exec(_handleInterleave.get(), static_cast<T *>(_in.pBuf), _peak.get());
   TISP_clippingDetector_update_exec(_handleUpdate.get(), _peak.get(), static_cast<int32_t *>(_out.pBuf));
}

template <typename T> void *ClippingDetector<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> size_t ClippingDetector<T>::getNumInputs() const noexcept { return 1; }

template <typename T> void *ClippingDetector<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t ClippingDetector<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void ClippingDetector<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addrs.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void ClippingDetector<T>::exec() noexcept { (this->*_execImpl)(); }

template <typename T>
bool ClippingDetector<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("ClippingDetector::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<ClippingDetectorParamId>(paramId)) {
      case ClippingDetectorParamId::kThresholdDb: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("ClippingDetector::setParams",
                                              "Value size smaller than expected for kThresholdDb");
         }
         else {
            float thresholdDb;
            memcpy(&thresholdDb, value, sizeof(float));
            if ((thresholdDb < -100.0f) || (thresholdDb > 20.0f)) {
               errorCtx.setInvalidParameterError("ClippingDetector::setParams", "thresholdDb is out of range");
            }
            else {
               _tunableParams.thresholdDb = thresholdDb;
            }
         }
         break;
      }
      case ClippingDetectorParamId::kAttackTime: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("ClippingDetector::setParams",
                                              "Value size smaller than expected for kAttackTime");
         }
         else {
            float attackTime;
            memcpy(&attackTime, value, sizeof(float));
            if ((attackTime < 0.0f) || (attackTime > 1.0f)) {
               errorCtx.setInvalidParameterError("ClippingDetector::setParams", "attackTime is out of range");
            }
            else {
               _tunableParams.attackTime = attackTime;
            }
         }
         break;
      }
      case ClippingDetectorParamId::kReleaseTime: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("ClippingDetector::setParams",
                                              "Value size smaller than expected for kReleaseTime");
         }
         else {
            float releaseTime;
            memcpy(&releaseTime, value, sizeof(float));
            if ((releaseTime < 0.0f) || (releaseTime > 10.0f)) {
               errorCtx.setInvalidParameterError("ClippingDetector::setParams", "releaseTime is out of range");
            }
            else {
               _tunableParams.releaseTime = releaseTime;
            }
         }
         break;
      }
      case ClippingDetectorParamId::kHoldTime: {
         if (size < sizeof(float)) {
            errorCtx.setInvalidParameterError("ClippingDetector::setParams",
                                              "Value size smaller than expected for kHoldTime");
         }
         else {
            float holdTime;
            memcpy(&holdTime, value, sizeof(float));
            if ((holdTime < 0.0f) || (holdTime > 10.0f)) {
               errorCtx.setInvalidParameterError("ClippingDetector::setParams", "holdTime is out of range");
            }
            else {
               _tunableParams.holdTime = holdTime;
            }
         }
         break;
      }
      case ClippingDetectorParamId::kAll: {
         const ClippingDetectorTunableParams<T> *pParams = static_cast<const ClippingDetectorTunableParams<T> *>(value);
         if (size < sizeof(ClippingDetectorTunableParams<T>)) {
            errorCtx.setInvalidParameterError("ClippingDetector::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else if ((pParams->thresholdDb < -100.0f) || (pParams->thresholdDb > 20.0f)) {
            errorCtx.setInvalidParameterError("ClippingDetector::setParams", "thresholdDb is out of range");
         }
         else if ((pParams->attackTime < 0.0f) || (pParams->attackTime > 1.0f)) {
            errorCtx.setInvalidParameterError("ClippingDetector::setParams", "attackTime is out of range");
         }
         else if ((pParams->releaseTime < 0.0f) || (pParams->releaseTime > 10.0f)) {
            errorCtx.setInvalidParameterError("ClippingDetector::setParams", "releaseTime is out of range");
         }
         else if ((pParams->holdTime < 0.0f) || (pParams->holdTime > 10.0f)) {
            errorCtx.setInvalidParameterError("ClippingDetector::setParams", "holdTime is out of range");
         }
         else {
            _tunableParams = *pParams;
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("ClippingDetector::setParams", "Invalid paramId");
         break;
      }
   }

   // New coefficients for the next frame; the state (envelope, hold count) is kept
   if (errorCtx.isSuccess()) {
      TISP_clippingDetector_setCoeffs();
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool ClippingDetector<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("ClippingDetector::getParams", "value pointer is null");
   }
   else if (size == nullptr) {
      errorCtx.setNullPointerError("ClippingDetector::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<ClippingDetectorParamId>(paramId)) {
      case ClippingDetectorParamId::kThresholdDb: {
         if (*size < sizeof(float)) {
            errorCtx.setInvalidParameterError("ClippingDetector::getParams", "Value size smaller than expected");
         }
         else {
            memcpy(value, &_tunableParams.thresholdDb, sizeof(float));
         }
         *size = sizeof(float);
         break;
      }
      case ClippingDetectorParamId::kAttackTime: {
         if (*size < sizeof(float)) {
            errorCtx.setInvalidParameterError("ClippingDetector::getParams", "Value size smaller than expected");
         }
         else {
            memcpy(value, &_tunableParams.attackTime, sizeof(float));
         }
         *size = sizeof(float);
         break;
      }
      case ClippingDetectorParamId::kReleaseTime: {
         if (*size < sizeof(float)) {
            errorCtx.setInvalidParameterError("ClippingDetector::getParams", "Value size smaller than expected");
         }
         else {
            memcpy(value, &_tunableParams.releaseTime, sizeof(float));
         }
         *size = sizeof(float);
         break;
      }
      case ClippingDetectorParamId::kHoldTime: {
         if (*size < sizeof(float)) {
            errorCtx.setInvalidParameterError("ClippingDetector::getParams", "Value size smaller than expected");
         }
         else {
            memcpy(value, &_tunableParams.holdTime, sizeof(float));
         }
         *size = sizeof(float);
         break;
      }
      case ClippingDetectorParamId::kAll: {
         if (*size < sizeof(ClippingDetectorTunableParams<T>)) {
            errorCtx.setInvalidParameterError("ClippingDetector::getParams", "Value size smaller than expected");
         }
         else {
            memcpy(value, &_tunableParams, sizeof(ClippingDetectorTunableParams<T>));
         }
         *size = sizeof(ClippingDetectorTunableParams<T>);
         break;
      }
      default:
         errorCtx.setInvalidParameterError("ClippingDetector::getParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template class ClippingDetector<float>;

} // namespace AUDIOLIB
} // namespace TISP
