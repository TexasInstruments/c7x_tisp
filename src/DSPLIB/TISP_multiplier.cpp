// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_DSPLIB_common.hpp"
#include <TISP_multiplier.hpp>
#include <cstdio>

namespace TISP {
namespace DSPLIB {

template <typename T>
Multiplier<T>::Multiplier(const TISP_BufDescList      *pInputs,
                          const TISP_BufDescList      *pOutputs,
                          const MultiplierConfig *pConfig,
                          const char                  *nodeName,
                          uint32_t                     nodeId,
                          ErrorCtxt                   &errorCtx)
    : _inputs{}, _out{}, _numInputs(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("Multiplier constructor", "config pointer pConfig is null");
   }

   // Buffer checks (skipped once an error is set): 1 to kMaxSrcAddr inputs, one output
   if (TISP_checkBufDescList<T>(pInputs, 1U, static_cast<size_t>(kMaxSrcAddr), "Multiplier constructor (inputs)",
                                errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "Multiplier constructor (outputs)", errorCtx)) {
      _numInputs = pInputs->numBufs;
      _out       = pOutputs->pDesc[0];

      for (size_t i = 0U; (i < _numInputs) && errorCtx.isSuccess(); i++) {
         if (pInputs->pDesc[i].isInterleave != _out.isInterleave) { // NOLINT(MISRA.PTR.ARITH)
            errorCtx.setInvalidParameterError("Multiplier constructor", "input and output interleave must match");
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
                      "numInputs=%zu,oneChannelOutput=%u,isInterleave=%u", _numInputs,
                      static_cast<unsigned>(pConfig->oneChannelOutput), static_cast<unsigned>(_out.isInterleave));
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      /***********************************************************************/
      /* Initialize data structures required by DSPLIB_multiplier from DSPLIB */
      /***********************************************************************/

      DSPLIB_multiplier_InitArgs kerInitArgs;
      kerInitArgs.funcStyle        = DSPLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.numInputs        = static_cast<uint32_t>(_numInputs);
      kerInitArgs.oneChannelOutput = pConfig->oneChannelOutput ? 1U : 0U;
      kerInitArgs.isInterleave     = _out.isInterleave;

      _handle = make_unique_handle<char>(DSPLIB_multiplier_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("Multiplier constructor", "failed to allocate multiplier handle");
      }
      else {
         DSPLIB_bufParams2D_t bufParamsOut = TISP_toDsplibBufParams2D<T>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/

         DSPLIB_STATUS status =
             DSPLIB_multiplier_init_checkParams(_handle.get(), bufParamsIn.data(), &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from DSPLIB for multiplier to set SE/SA params          */
         /******************************************************************************/

         if (errorCtx.remapXLIBError(status, "DSPLIB_multiplier_init_checkParams")) {
            status = DSPLIB_multiplier_init(_handle.get(), bufParamsIn.data(), &bufParamsOut, &kerInitArgs);
            errorCtx.remapXLIBError(status, "DSPLIB_multiplier_init");
         }
      }
   }
}

template <typename T> void *Multiplier<T>::getInputAddr(size_t index) const noexcept
{
   return (index < _numInputs) ? _inputs[index] : nullptr;
}

template <typename T> void *Multiplier<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t Multiplier<T>::getNumInputs() const noexcept { return _numInputs; }

template <typename T> size_t Multiplier<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void Multiplier<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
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

template <typename T> void Multiplier<T>::exec() noexcept
{
   DSPLIB_multiplier_exec(_handle.get(), _inputs.data(), _out.pBuf);
}

template class Multiplier<float>;
template class Multiplier<double>;

} // namespace DSPLIB
} // namespace TISP
