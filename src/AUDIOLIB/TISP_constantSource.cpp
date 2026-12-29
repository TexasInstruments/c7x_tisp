// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <AUDIOLIB/TISP_AUDIOLIB_types.hpp>
#include <TISP_constantSource.hpp>
#include <cstdio>

namespace TISP {
namespace AUDIOLIB {

//! [TISP::ConstantSource constructor]

template <typename T>
ConstantSource<T>::ConstantSource(const TISP_BufDescList     *pInputs,
                                  const TISP_BufDescList     *pOutputs,
                                  const ConstantSourceConfig *pConfig,
                                  const char                 *nodeName,
                                  uint32_t                    nodeId,
                                  ErrorCtxt                  &errorCtx)
    : _control(nullptr), _out{}, _hasControl(0U), _value(static_cast<T>(0)), _constant(static_cast<T>(0))
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("ConstantSource constructor", "config pointer pConfig is null");
   }
   else if (pConfig->hasControl > 1U) {
      errorCtx.setInvalidParameterError("ConstantSource constructor", "hasControl must be 0 or 1");
   }
   else {
      _hasControl = pConfig->hasControl;
   }

   // The number of inputs must equal hasControl
   const size_t numInputs = static_cast<size_t>(_hasControl);
   if (TISP_checkBufDescList<T>(pInputs, numInputs, numInputs, "ConstantSource constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "ConstantSource constructor (outputs)", errorCtx)) {
      _value    = static_cast<T>(pConfig->value);
      _constant = _value;
      _out      = pOutputs->pDesc[0];
      if (_hasControl == 1U) {
         _control = static_cast<T *>(pInputs->pDesc[0].pBuf);
      }

      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(),
                      "width=%zu, height=%zu, value=%.4f, hasControl=%u", _out.width, _out.height,
                      static_cast<double>(pConfig->value), static_cast<uint32_t>(_hasControl));
      // Without control the input list is empty; setNodeBufParams reads pDesc[0] of a non-null list.
      TISP_setNodeBufParams(&_nodeInfo.bufParams, (_hasControl == 1U) ? pInputs : nullptr, pOutputs);

      /***************************************************************************/
      /* Initialize data structures required by DSPLIB_blkCopyConst2D from DSPLIB */
      /***************************************************************************/
      DSPLIB_blkCopyConst2DInitArgs kerInitArgs;
      kerInitArgs.funcStyle = DSPLIB_FUNCTION_OPTIMIZED;

      _handle = make_unique_handle<char>(DSPLIB_blkCopyConst2D_getHandleSize(&kerInitArgs));
      if (!_handle) {
         errorCtx.setMemoryError("ConstantSource constructor", "failed to allocate ConstantSource handle");
      }
      else {
         // The kernel reads one scalar (_constant) and replicates it over the 2D output
         DSPLIB_bufParams1D_t bufParamsIn1{};
         DSPLIB_bufParams2D_t bufParamsOut{};
         bufParamsIn1.data_type = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);
         bufParamsIn1.dim_x     = 1U;
         bufParamsOut.data_type = static_cast<uint32_t>(AUDIOLIB_element_dType<T>::value);
         bufParamsOut.dim_x     = static_cast<uint32_t>(_out.width);
         bufParamsOut.dim_y     = static_cast<uint32_t>(_out.height);
         bufParamsOut.stride_y  = static_cast<int32_t>(_out.pitchBytes);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/
         DSPLIB_STATUS status =
             DSPLIB_blkCopyConst2D_init_checkParams(_handle.get(), &bufParamsIn1, &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from DSPLIB for blkCopyConst2D to set SE/SA params      */
         /******************************************************************************/
         if (errorCtx.remapXLIBError(status, "DSPLIB_blkCopyConst2D_init_checkParams")) {
            status = DSPLIB_blkCopyConst2D_init(_handle.get(), &bufParamsIn1, &bufParamsOut, &kerInitArgs);
            errorCtx.remapXLIBError(status, "DSPLIB_blkCopyConst2D_init");
         }
      }
   }
}

template <typename T> void *ConstantSource<T>::getInputAddr(size_t index) const noexcept
{
   return ((index == 0U) && (_hasControl == 1U)) ? static_cast<void *>(_control) : nullptr;
}

template <typename T> void *ConstantSource<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0U) ? _out.pBuf : nullptr;
}

template <typename T> size_t ConstantSource<T>::getNumInputs() const noexcept
{
   return static_cast<size_t>(_hasControl);
}

template <typename T> size_t ConstantSource<T>::getNumOutputs() const noexcept { return 1U; }

//! [TISP::ConstantSource setAddr]
template <typename T> void ConstantSource<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if ((_hasControl == 1U) && ((mode == kAddrModeIn) || (mode == kAddrModeInOut))) {
      _control = static_cast<T *>(addr.src[0]);
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addr.dst[0];
   }
}

template <typename T> void ConstantSource<T>::exec() noexcept
{
   _constant = (_hasControl == 1U) ? (_value * _control[0]) : _value;
   DSPLIB_blkCopyConst2D_exec(_handle.get(), &_constant, _out.pBuf);
}

template class ConstantSource<float>;

} // namespace AUDIOLIB
} // namespace TISP
