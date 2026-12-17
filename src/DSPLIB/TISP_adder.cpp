// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_DSPLIB_common.hpp"
#include <TISP_adder.hpp>
#include <cstdio>

namespace TISP {
namespace DSPLIB {

template <typename T>
Adder<T>::Adder(const TISP_BufDescList *pInputs,
                const TISP_BufDescList *pOutputs,
                const AdderConfig      *pConfig,
                const char             *nodeName,
                uint32_t                nodeId,
                ErrorCtxt              &errorCtx)
    : _inputs{}, _out{}, _numInputs(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("Adder constructor", "config pointer pConfig is null");
   }

   // Buffer checks (skipped once an error is set): 1 to kMaxSrcAddr inputs, one output
   if (TISP_checkBufDescList<T>(pInputs, 1U, static_cast<size_t>(kMaxSrcAddr), "Adder constructor (inputs)",
                                errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "Adder constructor (outputs)", errorCtx)) {
      _numInputs = pInputs->numBufs;
      _out       = pOutputs->pDesc[0];

      for (size_t i = 0U; (i < _numInputs) && errorCtx.isSuccess(); i++) {
         if (pInputs->pDesc[i].isInterleave != _out.isInterleave) { // NOLINT(MISRA.PTR.ARITH)
            errorCtx.setInvalidParameterError("Adder constructor", "input and output interleave must match");
         }
      }

      if (errorCtx.isSuccess() && !pConfig->oneChannelOutput) {
         const size_t numCh0 = (_out.isInterleave != 0U) ? pInputs->pDesc[0].width : pInputs->pDesc[0].height;
         for (size_t i = 1U; (i < _numInputs) && errorCtx.isSuccess(); i++) {
            const TISP_BufDesc2D &in = pInputs->pDesc[i]; // NOLINT(MISRA.PTR.ARITH)
            if (((_out.isInterleave != 0U) ? in.width : in.height) != numCh0) {
               errorCtx.setInvalidParameterError("Adder constructor",
                                                 "all inputs must have the same channel count unless oneChannelOutput");
            }
         }
      }
   }

   if (errorCtx.isSuccess()) {
      std::array<DSPLIB_bufParams2D_t, kMaxSrcAddr> bufParamsIn{};

      for (size_t i = 0U; i < _numInputs; i++) {
         const TISP_BufDesc2D &in = pInputs->pDesc[i]; // NOLINT(MISRA.PTR.ARITH)
         _inputs[i]               = in.pBuf;
         bufParamsIn[i]           = TISP_toDsplibBufParams2D<T>(in);
      }

      // Initialize _params and bufParams with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "numInputs=%zu,oneChannelOutput=%u,oneValueOutput=%u,isInterleave=%u", _numInputs,
                      static_cast<unsigned>(pConfig->oneChannelOutput), static_cast<unsigned>(pConfig->oneValueOutput),
                      static_cast<unsigned>(_out.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /******************************************************************************/
      /* Initialize data structures required by DSPLIB_adder from DSPLIB            */
      /******************************************************************************/

      DSPLIB_adder_InitArgs kerInitArgs;
      kerInitArgs.funcStyle        = DSPLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.numInputs        = static_cast<uint32_t>(_numInputs);
      kerInitArgs.isInterleave     = _out.isInterleave;
      kerInitArgs.oneChannelOutput = pConfig->oneChannelOutput ? 1U : 0U;
      kerInitArgs.oneValueOutput   = pConfig->oneValueOutput ? 1U : 0U;

      _handle = make_unique_handle<char>(DSPLIB_adder_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("Adder constructor", "failed to allocate adder handle");
      }
      else {
         DSPLIB_bufParams2D_t bufParamsOut = TISP_toDsplibBufParams2D<T>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/

         DSPLIB_STATUS status =
             DSPLIB_adder_init_checkParams(_handle.get(), bufParamsIn.data(), &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from DSPLIB for adder to set SE/SA params               */
         /******************************************************************************/

         if (errorCtx.remapXLIBError(status, "DSPLIB_adder_init_checkParams")) {
            status = DSPLIB_adder_init(_handle.get(), bufParamsIn.data(), &bufParamsOut, &kerInitArgs);
            errorCtx.remapXLIBError(status, "DSPLIB_adder_init");
         }
      }
   }
}

template <typename T> void *Adder<T>::getInputAddr(size_t index) const noexcept
{
   return (index < _numInputs) ? _inputs[index] : nullptr;
}

template <typename T> void *Adder<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t Adder<T>::getNumInputs() const noexcept { return _numInputs; }

template <typename T> size_t Adder<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void Adder<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      for (size_t i = 0U; i < _numInputs; i++) {
         _inputs[i] = addrs.src[i];
      }
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addrs.dst[0];
   }
}

template <typename T> void Adder<T>::exec() noexcept { DSPLIB_adder_exec(_handle.get(), _inputs.data(), _out.pBuf); }

template class Adder<int8_t>;
template class Adder<uint8_t>;
template class Adder<int16_t>;
template class Adder<uint16_t>;
template class Adder<int32_t>;
template class Adder<uint32_t>;
template class Adder<int64_t>;
template class Adder<uint64_t>;
template class Adder<float>;
template class Adder<double>;

} // namespace DSPLIB
} // namespace TISP
