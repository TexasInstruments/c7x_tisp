// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: Apache-2.0

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_logMelSpectrum.hpp>
#include "../common/TISP_mel_fbank_gen.hpp"

#include <c7x.h>
#include <cstdint>
#include <cstdio>
#include <memory>

namespace TISP {
namespace AUDIOLIB {

namespace {

/** @brief Round an element count up to the SE/SA alignment boundary. */
inline uint32_t alignUpElems(uint32_t count)
{
   constexpr uint32_t alignElems = static_cast<uint32_t>(TISP_SE_SA_ALIGN_BYTES / sizeof(float));
   return (count + alignElems - 1u) & ~(alignElems - 1u);
}

/* Newton-Raphson refinement coefficients for the single rsqrt step in the
 * magnitude kernel: y1 = y0 * (kRsqrtNewtonThreeHalves - kRsqrtNewtonHalf * x * y0^2). */
constexpr double kRsqrtNewtonHalf        = 0.5;
constexpr double kRsqrtNewtonThreeHalves = 1.5;

} /* anonymous namespace */

template <typename T>
LogMelSpectrum<T>::LogMelSpectrum(const TISP_BufDescList                *pInputs,
                                  const TISP_BufDescList                *pOutputs,
                                  const TISP_BufDescList                *pStates,
                                  void                                  *pScratch,
                                  size_t                                 scratchBytes,
                                  const LogMelSpectrumConfig            *pConfig,
                                  const char                            *nodeName,
                                  uint32_t                               nodeId,
                                  ErrorCtxt                             &errorCtx)
    : _pX(nullptr), _pY(nullptr), _pMel(nullptr), _pState(nullptr),
      _pScratch(static_cast<T *>(pScratch)), _pStftScratch(nullptr), _pComplex(nullptr), _pPower(nullptr),
      _pMelSpec(nullptr), _fftSize(0u), _hopSize(0u), _numChannels(0u), _numInputSamples(0u), _numMelBins(0u),
      _numSpecBins(0u), _numWindows(0u), _overlapBufSize(0u), _power(static_cast<T>(0)),
      _logOffset(static_cast<T>(0)), _computeSpectrum(nullptr)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("LogMelSpectrum constructor", "build params pointer pConfig is null");
   }
   else if (pScratch == nullptr) {
      errorCtx.setNullPointerError("LogMelSpectrum constructor", "scratch pointer pScratch is null");
   }
   else {
      _fftSize     = pConfig->fftSize;
      _hopSize     = pConfig->hopSize;
      _numMelBins  = pConfig->numMelBins;
      _numSpecBins = (_fftSize / 2u) + 1u;
      _power       = static_cast<T>(pConfig->power);
      _logOffset   = static_cast<T>(pConfig->logOffset);
   }

   // Buffer checks (skipped once an error is set): one input, one output and one overlap state
   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "LogMelSpectrum constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "LogMelSpectrum constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pStates, 3U, 3U, "LogMelSpectrum constructor (states)", errorCtx)) {
      const TISP_BufDesc2D &in  = pInputs->pDesc[0];
      const TISP_BufDesc2D &out = pOutputs->pDesc[0];

      if ((in.isInterleave != 0U) || (out.isInterleave != 0U)) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "input and output must be non-interleaved");
      }
      else {
         _pX             = static_cast<T *>(in.pBuf);
         _pY             = static_cast<T *>(out.pBuf);
         _pState         = static_cast<T *>(pStates->pDesc[0].pBuf);
         _pMel           = static_cast<T *>(pStates->pDesc[2].pBuf);
         _numChannels    = static_cast<uint32_t>(in.height);
         _numInputSamples = static_cast<uint32_t>(in.width);
      }
   }

   /* fill params first so a node that fails validation still reports its configuration */
   (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                   "fftSize=%u,hopSize=%u,numCh=%u,numInputSamples=%u,numMelBins=%u,sampleRate=%u,"
                   "fMin=%g,fMax=%g,melScale=%u,melNorm=%u",
                   _fftSize, _hopSize, _numChannels, _numInputSamples, _numMelBins,
                   (pConfig != nullptr) ? pConfig->sampleRate : 0U, (pConfig != nullptr) ? pConfig->fMin : 0.0f,
                   (pConfig != nullptr) ? pConfig->fMax : 0.0f, (pConfig != nullptr) ? pConfig->melScale : 0U,
                   (pConfig != nullptr) ? pConfig->melNorm : 0U);

   /* scalar validation */
   if (errorCtx.isSuccess()) {
      if (_fftSize == 0u) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "fftSize must be greater than zero");
      }
      else if ((_fftSize & (_fftSize - 1u)) != 0u) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "fftSize must be a power of two");
      }
      else if (_hopSize == 0u) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "hopSize must be greater than zero");
      }
      else if (_hopSize > _fftSize) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "hopSize must not exceed fftSize");
      }
      else if (_numMelBins == 0u) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "numMelBins must be greater than zero");
      }
      else if (!(_power > static_cast<T>(0))) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "power must be greater than zero");
      }
      else if (pConfig->sampleRate == 0u) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "sampleRate must be greater than zero");
      }
      else if (!(pConfig->fMax > pConfig->fMin)) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "fMax must be greater than fMin");
      }
      else if ((pConfig->melScale > static_cast<uint32_t>(MelScale::kSlaney)) ||
               (pConfig->melNorm > static_cast<uint32_t>(MelNorm::kSlaney))) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "melScale and melNorm must be 0 or 1");
      }
      else if (_numInputSamples < _hopSize) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor", "numInputSamples must be >= hopSize");
      }
      else if ((_numInputSamples % _hopSize) != 0u) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor",
                                           "numInputSamples must be a multiple of hopSize");
      }
      else {
         /* Nothing to do here */
      }
   }

   /* derived geometry and descriptor-size checks — only after the scalar params are validated */
   if (errorCtx.isSuccess()) {
      _numWindows     = calcNumWindows(_fftSize, _hopSize, _numInputSamples);
      _overlapBufSize = calcOverlapBufSize(_fftSize, _hopSize, _numInputSamples);

      const size_t stateElems = (pStates->pDesc[0].width * pStates->pDesc[0].height);
      const size_t needState  = static_cast<size_t>(_numChannels) * _overlapBufSize;
      const size_t scratchNeed =
          static_cast<size_t>(calcScratchSize(_fftSize, _hopSize, _numInputSamples, _numMelBins, _numChannels)) *
          sizeof(T);

      if (pOutputs->pDesc[0].height != _numChannels) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor",
                                           "output must have one row per input channel");
      }
      else if (pOutputs->pDesc[0].width != (static_cast<size_t>(_numWindows) * _numMelBins)) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor",
                                           "output width must be numWindows * numMelBins");
      }
      else if (stateElems < ((needState > 0U) ? needState : 1U)) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor",
                                           "state buffer is smaller than overlapBufSize * numChannels");
      }
      else if ((pStates->pDesc[2].width * pStates->pDesc[2].height) < (static_cast<size_t>(_numSpecBins) * _numMelBins)) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor",
                                           "mel state buffer is smaller than (fftSize/2+1) * numMelBins");
      }
      else if (scratchBytes < scratchNeed) {
         errorCtx.setInvalidParameterError("LogMelSpectrum constructor",
                                           "scratchBytes is smaller than calcScratchSize() elements");
      }
      else {
         TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);
      }
   }

   /* bind the spectrum kernel once here so exec() stays branch-free */
   if (_power == static_cast<T>(2)) {
      _computeSpectrum = &LogMelSpectrum<T>::computeMagSquared;
   }
   else if (_power == static_cast<T>(1)) {
      _computeSpectrum = &LogMelSpectrum<T>::computeMagnitude;
   }
   else {
      _computeSpectrum = &LogMelSpectrum<T>::computePowerGeneral;
   }

   if (errorCtx.isSuccess()) {
      /* carve the caller scratch into aligned sub-regions.
       * layout: [stftScratch | complex | power | melSpec].
       * complex/power/mel are batched over all channels (Stft emits all channels).
       * All |.|^power paths compute the spectrogram (MatMul's A input) in place
       * in _pPower. */
      const uint32_t totalFrames  = _numChannels * _numWindows;
      const bool     generalPower = (_power != static_cast<T>(1)) && (_power != static_cast<T>(2));

      const uint32_t stftElems    = Stft<T>::calcScratchSize(_fftSize, _hopSize, _numInputSamples, _numChannels);
      const uint32_t complexElems = totalFrames * (_fftSize + 2u);
      const uint32_t powerElems   = totalFrames * _numSpecBins;

      const uint32_t offStft    = 0u;
      const uint32_t offComplex = offStft + alignUpElems(stftElems);
      const uint32_t offPower   = offComplex + alignUpElems(complexElems);
      const uint32_t offMelSpec = offPower + alignUpElems(powerElems);

      _pStftScratch = &_pScratch[offStft];
      _pComplex     = &_pScratch[offComplex];
      _pPower       = &_pScratch[offPower];
      _pMelSpec     = &_pScratch[offMelSpec];

      /* internal windowing + batched RFFT: input -> _pComplex (onesided half spectrum).
       * Stft owns the overlap-state framing (and zero-inits the state). */
      const size_t           complexPitch = static_cast<size_t>(_numWindows) * (_fftSize + 2u) * sizeof(T);
      const TISP_BufDesc2D   stftOut      = {_pComplex, ElementDType<T>::value, complexPitch / sizeof(T),
                                             _numChannels, complexPitch, 0U};
      const TISP_BufDescList stftOutputs  = {&stftOut, 1U};

      StftConfig stftConfig;
      stftConfig.fftSize  = _fftSize;
      stftConfig.hopSize  = _hopSize;
      stftConfig.onesided = true;
      stftConfig.windowType     = pConfig->windowType;
      stftConfig.windowLength   = pConfig->windowLength;
      stftConfig.windowAlign    = pConfig->windowAlign;
      stftConfig.windowPeriodic = pConfig->windowPeriodic;

      /* the Stft owns states 0 (overlap) and 1 (window); state 2 is the mel matrix */
      const TISP_BufDescList stftStates = {pStates->pDesc, 2U};

      melFbankGen<T>(_pMel, _numSpecBins, _numMelBins, pConfig->sampleRate, static_cast<T>(pConfig->fMin),
                     static_cast<T>(pConfig->fMax), static_cast<MelScale>(pConfig->melScale),
                     static_cast<MelNorm>(pConfig->melNorm));

      _stftNode = TISP::make_unique_node<Stft<T>>(pInputs, &stftOutputs, &stftStates, _pStftScratch,
                                                  static_cast<size_t>(stftElems) * sizeof(T), &stftConfig,
                                                  "Stft", 0U, errorCtx);
      if (_stftNode == nullptr) {
         errorCtx.setMemoryError("LogMelSpectrum constructor", "failed to allocate Stft node from L2 arena");
      }

      /* internal mel matmul: [totalFrames x numSpecBins] * [numSpecBins x numMelBins] -> [totalFrames x numMelBins]. */
      if (errorCtx.isSuccess()) {
         _matMulNode = TISP::make_unique_node<TISP::DSPLIB::MatMul<T>>(
             _pPower, _pMel, _pMelSpec, static_cast<size_t>(_numSpecBins), static_cast<size_t>(totalFrames),
             static_cast<size_t>(_numMelBins), static_cast<size_t>(_numSpecBins),
             static_cast<size_t>(_numSpecBins) * sizeof(T), static_cast<size_t>(_numMelBins) * sizeof(T),
             static_cast<size_t>(_numMelBins) * sizeof(T), errorCtx);
         if (_matMulNode == nullptr) {
            errorCtx.setMemoryError("LogMelSpectrum constructor", "failed to allocate MatMul node from L2 arena");
         }
      }

      /* internal offset-add: broadcast +logOffset in-place on the mel spectrogram. */
      if (errorCtx.isSuccess()) {
         _addOffsetNode = TISP::make_unique_node<TISP::DSPLIB::AddConstant<T>>(
             &_logOffset, _pMelSpec, _pMelSpec, static_cast<size_t>(totalFrames) * _numMelBins, errorCtx);
         if (_addOffsetNode == nullptr) {
            errorCtx.setMemoryError("LogMelSpectrum constructor", "failed to allocate AddConstant node from L2 arena");
         }
      }

      /* internal natural log: _pMelSpec -> pY (all channels, batched). */
      if (errorCtx.isSuccess()) {
         _logNode = TISP::make_unique_node<TISP::MATHLIB::Log<T>>(
             static_cast<size_t>(totalFrames) * _numMelBins, _pMelSpec, _pY, errorCtx);
         if (_logNode == nullptr) {
            errorCtx.setMemoryError("LogMelSpectrum constructor", "failed to allocate Log node from L2 arena");
         }
      }

      if (errorCtx.isSuccess() && generalPower) {
         /* general |.|^p = exp((p/2) * ln(mag2)); computed in place in _pPower. */
         const size_t specElems = static_cast<size_t>(totalFrames) * _numSpecBins;
         _powLogNode            = TISP::make_unique_node<TISP::MATHLIB::Log<T>>(specElems, _pPower, _pPower, errorCtx);
         _powExpNode            = TISP::make_unique_node<TISP::MATHLIB::Exp<T>>(specElems, _pPower, _pPower, errorCtx);
         if ((_powLogNode == nullptr) || (_powExpNode == nullptr)) {
            errorCtx.setMemoryError("LogMelSpectrum constructor", "failed to allocate power ln/exp nodes");
         }
      }

      /* mag2 SE/SA templates. */
      {
         using fvec = typename c7x::make_full_vector<T>::type;

         const uint32_t specElems = totalFrames * _numSpecBins; /* complex = output reals */

         _seMagDec.ELETYPE = c7x::se_eletype<fvec>::value;
         _seMagDec.VECLEN  = c7x::se_veclen<fvec>::value;
         _seMagDec.DIMFMT  = __SE_DIMFMT_1D;
         _seMagDec.DECIM   = __SE_DECIM_2;
         _seMagDec.ICNT0   = 2u * specElems;

         _saMagFull.VECLEN = c7x::sa_veclen<fvec>::value;
         _saMagFull.DIMFMT = __SA_DIMFMT_1D;
         _saMagFull.ICNT0  = specElems;

         /* full-width real in-place scale for the general ln -> scale -> exp path */
         _seScale.ELETYPE = c7x::se_eletype<fvec>::value;
         _seScale.VECLEN  = c7x::se_veclen<fvec>::value;
         _seScale.DIMFMT  = __SE_DIMFMT_1D;
         _seScale.ICNT0   = specElems;

         _saScale.VECLEN = c7x::sa_veclen<fvec>::value;
         _saScale.DIMFMT = __SA_DIMFMT_1D;
         _saScale.ICNT0  = specElems;
      }
   }
}

/* =========================================================================
 * exec stages
 * ========================================================================= */

/* power == 2: |z|^2 = re^2 + im^2.*/
template <typename T> void LogMelSpectrum<T>::computeMagSquared() noexcept
{
   using fvec = typename c7x::make_full_vector<T>::type;

   T *restrict    pOut    = _pPower;
   const uint32_t n       = _numChannels * _numWindows * _numSpecBins;
   const int32_t  numVecs = static_cast<int32_t>((n + c7x::element_count_of<fvec>::value - 1u) /
                                                 c7x::element_count_of<fvec>::value);

   __SE0_OPEN(_pComplex, _seMagDec);
   __SE1_OPEN(&_pComplex[1], _seMagDec);
   __SA0_OPEN(_saMagFull);
   //8 + trip_cnt * 1
   for (int32_t v = 0; v < numVecs; v++) {
      fvec    re   = c7x::strm_eng<0, fvec>::get_adv(); /* reals */
      fvec    im   = c7x::strm_eng<1, fvec>::get_adv(); /* imags */
      fvec    mag2 = (re * re) + (im * im);
      __vpred pred = c7x::strm_agen<0, fvec>::get_vpred();
      fvec   *addr = c7x::strm_agen<0, fvec>::get_adv(pOut);
      __vstore_pred(pred, addr, mag2);
   }
   __SE0_CLOSE();
   __SE1_CLOSE();
   __SA0_CLOSE();
}

/* power == 1: |z| = sqrt(mag2). Fuses mag2 and sqrt in a single SE/SA pass; sqrt
 * via rsqrt + one Newton step, with a zero guard (mag2 <= 0 -> 0) for silence
*/
template <typename T> void LogMelSpectrum<T>::computeMagnitude() noexcept
{
   using fvec = typename c7x::make_full_vector<T>::type;

   T *restrict    pOut    = _pPower;
   const uint32_t n       = _numChannels * _numWindows * _numSpecBins;
   const int32_t  numVecs = static_cast<int32_t>((n + c7x::element_count_of<fvec>::value - 1u) /
                                                 c7x::element_count_of<fvec>::value);
   const fvec     half    = (fvec) static_cast<T>(kRsqrtNewtonHalf);
   const fvec     oneP5   = (fvec) static_cast<T>(kRsqrtNewtonThreeHalves);
   const fvec     zero    = (fvec) static_cast<T>(0);

   __SE0_OPEN(_pComplex, _seMagDec);
   __SE1_OPEN(&_pComplex[1], _seMagDec);
   __SA0_OPEN(_saMagFull);
   for (int32_t v = 0; v < numVecs; v++) {
      fvec re   = c7x::strm_eng<0, fvec>::get_adv(); /* reals */
      fvec im   = c7x::strm_eng<1, fvec>::get_adv(); /* imags */
      fvec mag2 = (re * re) + (im * im);

      fvec p0 = __recip_sqrt(mag2);       /* ~1/sqrt(mag2)             */
      fvec d0 = p0 * mag2;
      fvec p1 = oneP5 - (d0 * p0 * half); /* Newton refinement         */
      fvec y  = mag2 * p0 * p1;           /* sqrt(mag2) = mag2 * rsqrt */

      __vpred le0 = __cmp_le_pred(mag2, zero);
      y           = __select(le0, zero, y); /* mag2 <= 0 -> 0 (silence) */

      __vpred pred = c7x::strm_agen<0, fvec>::get_vpred();
      fvec   *addr = c7x::strm_agen<0, fvec>::get_adv(pOut);
      __vstore_pred(pred, addr, y);
   }
   __SE0_CLOSE();
   __SE1_CLOSE();
   __SA0_CLOSE();
}

/*
 * general power p (p != 1, 2): |z|^p = (re^2+im^2)^(p/2) = exp((p/2)*ln(mag2)),
 * computed in place in _pPower: mag2 -> ln (node) -> scale by p/2 (inline SE
 * loop) -> exp (node).
 */
template <typename T> void LogMelSpectrum<T>::computePowerGeneral() noexcept
{
   using fvec = typename c7x::make_full_vector<T>::type;

   T *restrict    pOut    = _pPower;
   const uint32_t n       = _numChannels * _numWindows * _numSpecBins;
   const fvec     halfV   = (fvec) (_power * static_cast<T>(0.5));
   const int32_t  numVecs = static_cast<int32_t>((n + c7x::element_count_of<fvec>::value - 1u) /
                                                 c7x::element_count_of<fvec>::value);

   computeMagSquared(); /* _pPower = mag2     */
   _powLogNode->exec(); /* _pPower = ln(mag2) */

   __SE0_OPEN(_pPower, _seScale);
   __SA0_OPEN(_saScale);
   for (int32_t v = 0; v < numVecs; v++) {
      fvec    x    = c7x::strm_eng<0, fvec>::get_adv();
      __vpred pred = c7x::strm_agen<0, fvec>::get_vpred();
      fvec   *addr = c7x::strm_agen<0, fvec>::get_adv(pOut);
      __vstore_pred(pred, addr, x * halfV); /* scale by p/2 */
   }
   __SE0_CLOSE();
   __SA0_CLOSE();

   _powExpNode->exec(); /* _pPower = exp((p/2)*ln(mag2)) = mag2^(p/2) */
}

template <typename T> void LogMelSpectrum<T>::exec() noexcept
{
   _stftNode->exec();           /* pX -> _pComplex (windowed, batched RFFT, all channels) */
   (this->*_computeSpectrum)(); /* _pComplex -> _pPower (|.|^power), kernel bound at ctor  */
   _matMulNode->exec();         /* _pPower * _pMel -> _pMelSpec                            */
   _addOffsetNode->exec();      /* _pMelSpec += _logOffset (broadcast, in place)           */
   _logNode->exec();            /* log(_pMelSpec) -> _pY                                   */
}

/* =========================================================================
 * VirtualOp accessors / setAddr
 * ========================================================================= */

template <typename T> void *LogMelSpectrum<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? static_cast<void *>(_pX) : nullptr;
}

template <typename T> void *LogMelSpectrum<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? static_cast<void *>(_pY) : nullptr;
}

template <typename T> size_t LogMelSpectrum<T>::getNumInputs() const noexcept { return 1; }

template <typename T> size_t LogMelSpectrum<T>::getNumOutputs() const noexcept { return 1; }

/* Update this node's I/O and immediately propagate it to the composed endpoints:
 * the internal Stft consumes the input (pX) and the internal Log produces the
 * output (pY). Interior scratch pointers are fixed, so nothing else needs
 * rebinding. Rebinding here (rather than deferring to exec()) keeps the node and
 * its sub-nodes consistent as soon as setAddr() returns. */
template <typename T> void LogMelSpectrum<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _pX = static_cast<T *>(addr.src[0]);
      SetAddr_t stftAddr{};
      stftAddr.src[0] = _pX;
      _stftNode->setAddr(stftAddr, kAddrModeIn);
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _pY = static_cast<T *>(addr.dst[0]);
      SetAddr_t logAddr{};
      logAddr.dst[0] = _pY;
      _logNode->setAddr(logAddr, kAddrModeOut);
   }
}

template <typename T> uint32_t LogMelSpectrum<T>::getNumWindows() const noexcept { return _numWindows; }

template <typename T> uint32_t LogMelSpectrum<T>::getNumSpectrogramBins() const noexcept { return _numSpecBins; }

template <typename T> uint32_t LogMelSpectrum<T>::getOverlapBufSize() const noexcept { return _overlapBufSize; }

/* =========================================================================
 * static planners
 * ========================================================================= */

template <typename T>
uint32_t
LogMelSpectrum<T>::calcOverlapBufSize(uint32_t fftSize, uint32_t hopSize, uint32_t numInputSamples) noexcept
{
   uint32_t overlapBufSize;
   if (numInputSamples < fftSize) {
      overlapBufSize = fftSize - hopSize;
   }
   else {
      uint32_t firstFrameWindows = (numInputSamples - fftSize) / hopSize + 1u;
      overlapBufSize             = numInputSamples - (firstFrameWindows * hopSize);
   }
   return overlapBufSize;
}

template <typename T>
uint32_t LogMelSpectrum<T>::calcNumWindows(uint32_t fftSize, uint32_t hopSize, uint32_t numInputSamples) noexcept
{
   uint32_t overlapBufSize = calcOverlapBufSize(fftSize, hopSize, numInputSamples);
   return (overlapBufSize + numInputSamples - fftSize) / hopSize + 1u;
}

template <typename T> uint32_t LogMelSpectrum<T>::calcNumSpectrogramBins(uint32_t fftSize) noexcept
{
   return (fftSize / 2u) + 1u;
}

template <typename T>
uint32_t LogMelSpectrum<T>::calcScratchSize(uint32_t fftSize,
                                            uint32_t hopSize,
                                            uint32_t numInputSamples,
                                            uint32_t numMelBins,
                                            uint32_t numChannels) noexcept
{
   const uint32_t numWindows   = calcNumWindows(fftSize, hopSize, numInputSamples);
   const uint32_t numSpecBins  = calcNumSpectrogramBins(fftSize);
   const uint32_t totalFrames  = numChannels * numWindows;

   /* layout: [stftScratch | complex | power | melSpec]. All |.|^power paths compute
    * the spectrogram in place in the power region, so the size is power-independent. */
   const uint32_t stftElems    = Stft<T>::calcScratchSize(fftSize, hopSize, numInputSamples, numChannels);
   const uint32_t complexElems = totalFrames * (fftSize + 2u);
   const uint32_t powerElems   = totalFrames * numSpecBins;
   const uint32_t melElems     = totalFrames * numMelBins;

   return alignUpElems(stftElems) + alignUpElems(complexElems) + alignUpElems(powerElems) + alignUpElems(melElems);
}

template <typename T>
float LogMelSpectrum<T>::calcTotalMemKB(uint32_t fftSize,
                                        uint32_t hopSize,
                                        uint32_t numChannels,
                                        uint32_t numInputSamples,
                                        uint32_t numMelBins) noexcept
{
   const uint32_t numWindows     = calcNumWindows(fftSize, hopSize, numInputSamples);
   const uint32_t overlapBufSize = calcOverlapBufSize(fftSize, hopSize, numInputSamples);
   const uint32_t numSpecBins    = calcNumSpectrogramBins(fftSize);
   const uint32_t scratchElems   = calcScratchSize(fftSize, hopSize, numInputSamples, numMelBins, numChannels);

   const uint32_t totalElems = (numInputSamples * numChannels) + (numWindows * numMelBins * numChannels) + fftSize +
                               (numSpecBins * numMelBins) + (overlapBufSize * numChannels) + scratchElems;

   return static_cast<float>(totalElems * sizeof(T)) / 1024.0f;
}

/***************************/
/* Explicit instantiation  */
/***************************/

template class LogMelSpectrum<float>;

} /* namespace AUDIOLIB */
} /* namespace TISP */

/* ======================================================================== */
/*  End of file:  TISP_logMelSpectrum.cpp                                   */
/* ======================================================================== */
