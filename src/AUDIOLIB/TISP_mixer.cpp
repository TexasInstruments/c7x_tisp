// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "DSPLIB_interleave/DSPLIB_interleave.h"
#include "DSPLIB_matMul/DSPLIB_matMul.h"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include "common/AUDIOLIB_bufParams.h"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_mixer.hpp>
#include <cstddef>
#include <cstring>
#include <memory>

namespace TISP {
namespace AUDIOLIB {

namespace {
constexpr size_t kScratchAlignBytes = 64U;
} // namespace

template <typename T>
size_t Mixer<T>::calcScratchBytes(size_t totalInChannels,
                                  size_t numOutChannels,
                                  size_t numSamples,
                                  bool   isInterleave) noexcept
{
   const size_t rowBytes = numSamples * sizeof(T);
   const size_t aggBytes = ((totalInChannels * rowBytes) + kScratchAlignBytes - 1U) & ~(kScratchAlignBytes - 1U);
   return aggBytes + (isInterleave ? (numOutChannels * rowBytes) : 0U);
}

//! [TISP::Mixer constructor]

template <typename T>
Mixer<T>::Mixer(const TISP_BufDescList      *pInputs,
                const TISP_BufDescList      *pOutputs,
                void                        *pScratch,
                size_t                       scratchBytes,
                const T                     *pMixerCoeff,
                const char                  *nodeName,
                uint32_t                     nodeId,
                ErrorCtxt                   &errorCtx)
    : _numInputs(0U), _in{}, _out{}, _pY(nullptr), _pYTemp(nullptr), _pCoeff(nullptr),
      _pScratch(static_cast<T *>(pScratch)), _inputPtrs{}, _isInterleave(false), _execImpl(nullptr)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pMixerCoeff == nullptr) {
      errorCtx.setNullPointerError("Mixer constructor", "mixing coefficient pointer pMixerCoeff is null");
   }
   else if (pScratch == nullptr) {
      errorCtx.setNullPointerError("Mixer constructor", "scratch pointer pScratch is null");
   }
   else {
      _pCoeff = pMixerCoeff;
   }

   size_t numSamples     = 0U;
   size_t totalInCh      = 0U;
   size_t numOutCh       = 0U;
   size_t coeffPitch     = 0U;
   size_t scratchPitch   = 0U;

   // Buffer checks (skipped once an error is set): 1..kMaxSrcAddr inputs and one output
   if (TISP_checkBufDescList<T>(pInputs, 1U, static_cast<size_t>(kMaxSrcAddr), "Mixer constructor (inputs)",
                                errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "Mixer constructor (outputs)", errorCtx)) {
      _numInputs    = pInputs->numBufs;
      _out          = pOutputs->pDesc[0];
      _isInterleave = (_out.isInterleave == 1U);
      numSamples    = _isInterleave ? _out.height : _out.width;
      numOutCh      = _isInterleave ? _out.width : _out.height;

      for (size_t i = 0U; (i < _numInputs) && errorCtx.isSuccess(); i++) {
         const TISP_BufDesc2D &in = pInputs->pDesc[i]; // NOLINT(MISRA.PTR.ARITH)
         if (in.isInterleave != _out.isInterleave) {
            errorCtx.setInvalidParameterError("Mixer constructor", "input and output interleave must match");
         }
         else if ((_isInterleave ? in.height : in.width) != numSamples) {
            errorCtx.setInvalidParameterError("Mixer constructor", "every input must have the output sample count");
         }
         else {
            _in[i] = in;
            totalInCh += _isInterleave ? in.width : in.height;
         }
      }

      if (errorCtx.isSuccess()) {
         coeffPitch   = totalInCh * sizeof(T);
         scratchPitch = numSamples * sizeof(T);

         if (scratchBytes < calcScratchBytes(totalInCh, numOutCh, numSamples, _isInterleave)) {
            errorCtx.setInvalidParameterError("Mixer constructor", "scratchBytes is smaller than calcScratchBytes()");
         }
         else {
            _pY = static_cast<T *>(_out.pBuf);
            if (_isInterleave) {
               const size_t aggBytes = ((totalInCh * scratchPitch) + kScratchAlignBytes - 1U) &
                                       ~(kScratchAlignBytes - 1U);
               _pYTemp = reinterpret_cast<T *>(static_cast<uint8_t *>(pScratch) + aggBytes); // NOLINT(MISRA.PTR.ARITH)
            }
            for (size_t i = 0U; i < _numInputs; i++) {
               _inputPtrs[i] = _in[i].pBuf;
            }
         }
      }
   }

   (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                   "numInputs=%zu,totalInChannels=%zu,outChannels=%zu,numSamples=%zu,isInterleave=%u", _numInputs,
                   totalInCh, numOutCh, numSamples, static_cast<uint32_t>(_isInterleave));

   if (errorCtx.isSuccess()) {
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /***********************************************************************/
      /* Initialize data structures required by AUDIOLIB_inputAggregator     */
      /***********************************************************************/
      AUDIOLIB_inputAggregator_InitArgs kerInitArgs;
      kerInitArgs.funcStyle          = AUDIOLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.numInputs          = _numInputs;
      kerInitArgs.totalInChannels    = totalInCh;
      kerInitArgs.isInputInterleave  = _isInterleave ? 1U : 0U;
      kerInitArgs.isOutputInterleave = 0;

      _handle = make_unique_handle<char>(AUDIOLIB_inputAggregator_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("Mixer constructor", "failed to allocate inputAggregator handle");
      }

      if (errorCtx.isSuccess()) {
         AUDIOLIB_bufParams2D_t bufParamsIn[kMaxSrcAddr];
         for (size_t i = 0U; i < _numInputs; i++) {
            bufParamsIn[i] = TISP_toAudiolibBufParams2D<T>(_in[i]);
         }

         AUDIOLIB_bufParams2D_t bufParamsAgg;
         bufParamsAgg.data_type = AUDIOLIB_element_dType<T>::value;
         bufParamsAgg.dim_x     = static_cast<uint32_t>(numSamples);
         bufParamsAgg.dim_y     = static_cast<uint32_t>(totalInCh);
         bufParamsAgg.stride_y  = static_cast<int32_t>(scratchPitch);

         /******************************************************************************/
         /* Validate parameters, then set SE/SA params                                 */
         /******************************************************************************/
         AUDIOLIB_STATUS checkRet =
             AUDIOLIB_inputAggregator_init_checkParams(_handle.get(), bufParamsIn, &bufParamsAgg, &kerInitArgs);
         if (errorCtx.remapXLIBError(checkRet, "AUDIOLIB_inputAggregator_init_checkParams")) {
            AUDIOLIB_STATUS initRet =
                AUDIOLIB_inputAggregator_init(_handle.get(), bufParamsIn, &bufParamsAgg, &kerInitArgs);
            (void) errorCtx.remapXLIBError(initRet, "AUDIOLIB_inputAggregator_init");
         }
      }

      if (errorCtx.isSuccess()) {
         /* ================================================================= */
         /* Initialize DSPLIB_matMul: [outCh x totalInCh] * [totalInCh x N]   */
         /* ================================================================= */
         DSPLIB_matMul_InitArgs matMulArgs;
         matMulArgs.funcStyle = DSPLIB_FUNCTION_OPTIMIZED;

         _handleMatMul = make_unique_handle<char>(DSPLIB_matMul_getHandleSize(&matMulArgs));
         if (!_handleMatMul) {
            errorCtx.setMemoryError("Mixer constructor", "failed to allocate matMul handle");
         }

         if (errorCtx.isSuccess()) {
            DSPLIB_bufParams2D_t mmIn0;
            DSPLIB_bufParams2D_t mmIn1;
            DSPLIB_bufParams2D_t mmOut;

            mmIn0.data_type = AUDIOLIB_element_dType<T>::value;
            mmIn0.dim_x     = static_cast<uint32_t>(totalInCh);
            mmIn0.dim_y     = static_cast<uint32_t>(numOutCh);
            mmIn0.stride_y  = static_cast<int32_t>(coeffPitch);

            mmIn1.data_type = AUDIOLIB_element_dType<T>::value;
            mmIn1.dim_x     = static_cast<uint32_t>(numSamples);
            mmIn1.dim_y     = static_cast<uint32_t>(totalInCh);
            mmIn1.stride_y  = static_cast<int32_t>(scratchPitch);

            // Interleaved: the planar result goes to the temp region and is interleaved into the output
            mmOut.data_type = AUDIOLIB_element_dType<T>::value;
            mmOut.dim_x     = static_cast<uint32_t>(numSamples);
            mmOut.dim_y     = static_cast<uint32_t>(numOutCh);
            mmOut.stride_y  = static_cast<int32_t>(_isInterleave ? scratchPitch : _out.pitchBytes);

            DSPLIB_STATUS checkRet = DSPLIB_matMul_init_checkParams(
                static_cast<DSPLIB_kernelHandle>(_handleMatMul.get()), &mmIn0, &mmIn1, &mmOut, &matMulArgs);
            if (errorCtx.remapXLIBError(checkRet, "DSPLIB_matMul_init_checkParams")) {
               DSPLIB_STATUS initRet = DSPLIB_matMul_init(static_cast<DSPLIB_kernelHandle>(_handleMatMul.get()),
                                                          &mmIn0, &mmIn1, &mmOut, &matMulArgs);
               (void) errorCtx.remapXLIBError(initRet, "DSPLIB_matMul_init");
            }

            if (errorCtx.isSuccess() && _isInterleave) {
               DSPLIB_interleaveInitArgs kerInitArgsI;
               kerInitArgsI.funcStyle = DSPLIB_FUNCTION_OPTIMIZED;

               _handleInterleave = make_unique_handle<char>(DSPLIB_interleave_getHandleSize(&kerInitArgsI));
               if (!_handleInterleave) {
                  errorCtx.setMemoryError("Mixer constructor", "failed to allocate interleave handle");
               }
               else {
                  DSPLIB_bufParams2D_t bufParamsOutI;
                  bufParamsOutI.data_type = AUDIOLIB_element_dType<T>::value;
                  bufParamsOutI.dim_x     = static_cast<uint32_t>(_out.width);
                  bufParamsOutI.dim_y     = static_cast<uint32_t>(_out.height);
                  bufParamsOutI.stride_y  = static_cast<int32_t>(_out.pitchBytes);

                  DSPLIB_STATUS checkRetI = DSPLIB_interleave_init_checkParams(_handleInterleave.get(), &mmOut,
                                                                               &bufParamsOutI, &kerInitArgsI);
                  if (errorCtx.remapXLIBError(checkRetI, "DSPLIB_interleave_init_checkParams")) {
                     DSPLIB_STATUS initRetI =
                         DSPLIB_interleave_init(_handleInterleave.get(), &mmOut, &bufParamsOutI, &kerInitArgsI);
                     (void) errorCtx.remapXLIBError(initRetI, "DSPLIB_interleave_init");
                  }
               }
            }

            if (errorCtx.isSuccess()) {
               _execImpl = _isInterleave ? &Mixer::_execInterleaved : &Mixer::_execNonInterleaved;
            }
         }
      }
   }
}

template <typename T> void *Mixer<T>::getInputAddr(size_t index) const noexcept
{
   void *result = nullptr;
   if (index < _numInputs) {
      result = _in[index].pBuf;
   }
   return result;
}

template <typename T> void *Mixer<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? static_cast<void *>(_pY) : nullptr;
}

template <typename T> size_t Mixer<T>::getNumInputs() const noexcept { return _numInputs; }

template <typename T> size_t Mixer<T>::getNumOutputs() const noexcept { return 1; }

//! [TISP::Mixer setAddr]
template <typename T> void Mixer<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      for (size_t i = 0U; i < _numInputs; i++) {
         _in[i].pBuf   = addr.src[i];
         _inputPtrs[i] = addr.src[i];
      }
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addr.dst[0];
      _pY       = static_cast<T *>(addr.dst[0]);
   }
}

template <typename T> void Mixer<T>::_execNonInterleaved() noexcept
{
   // 2. Perform Matrix Multiplication
   DSPLIB_matMul_exec(static_cast<DSPLIB_kernelHandle>(_handleMatMul.get()), const_cast<void *>(static_cast<const void *>(_pCoeff)),
                      static_cast<void *>(_pScratch), static_cast<void *>(_pY));
}

template <typename T> void Mixer<T>::_execInterleaved() noexcept
{
   // 2. Perform Matrix Multiplication
   DSPLIB_matMul_exec(static_cast<DSPLIB_kernelHandle>(_handleMatMul.get()), const_cast<void *>(static_cast<const void *>(_pCoeff)),
                      static_cast<void *>(_pScratch), static_cast<void *>(_pYTemp));
   // 3. Interleave the output
   DSPLIB_interleave_exec(static_cast<DSPLIB_kernelHandle>(_handleInterleave.get()), static_cast<void *>(_pYTemp),
                          static_cast<void *>(_pY));
}

template <typename T> void Mixer<T>::exec() noexcept
{
   // 1. Aggregate inputs
   AUDIOLIB_inputAggregator_exec(_handle.get(), _inputPtrs.data(), static_cast<void *>(_pScratch));

   (this->*_execImpl)();
}

//! [TISP::Mixer getNodeName]

//! [TISP::Mixer getNodeId]

//! [TISP::Mixer getParams]

template class Mixer<float>;
template class Mixer<double>;

} // namespace AUDIOLIB
} // namespace TISP
