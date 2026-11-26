// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_DSPLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_integerToBitField.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace DSPLIB {

template <typename Tin, typename Tout>
IntegerToBitField<Tin, Tout>::IntegerToBitField(const TISP_BufDescList        *pInputs,
                                                const TISP_BufDescList        *pOutputs,
                                                const IntegerToBitFieldConfig *pConfig,
                                                const char                    *nodeName,
                                                uint32_t                       nodeId,
                                                ErrorCtxt                     &errorCtx)
    : _in{}, _out{}, _config{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   _config = (pConfig != nullptr) ? *pConfig : IntegerToBitFieldConfig{};

   if (TISP_checkBufDescList<Tin>(pInputs, 1U, 1U, "IntegerToBitField constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<Tout>(pOutputs, 1U, 1U, "IntegerToBitField constructor (outputs)", errorCtx)) {
      _in  = pInputs->pDesc[0];
      _out = pOutputs->pDesc[0];

      if (_in.isInterleave != 0U) {
         errorCtx.setInvalidParameterError("IntegerToBitField constructor", "input 0 must be planar");
      }
      else if (_out.isInterleave != 0U) {
         errorCtx.setInvalidParameterError("IntegerToBitField constructor", "output 0 must be planar");
      }
      else if ((_config.numBits < 1U) || (_config.numBits > 64U)) {
         errorCtx.setInvalidParameterError("IntegerToBitField constructor", "numBits is out of range");
      }
      else if (_config.bitOrder > 1U) {
         errorCtx.setInvalidParameterError("IntegerToBitField constructor", "bitOrder is out of range");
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

      DSPLIB_integerToBitField_InitArgs kerInitArgs;
      kerInitArgs.funcStyle = DSPLIB_FUNCTION_OPTIMIZED;
      kerInitArgs.numBits   = pConfig->numBits;
      kerInitArgs.bitOrder  = pConfig->bitOrder;

      _handle = make_unique_handle<char>(DSPLIB_integerToBitField_getHandleSize(&kerInitArgs));

      if (!_handle) {
         errorCtx.setMemoryError("IntegerToBitField constructor", "failed to allocate integerToBitField handle");
      }
      else {
         DSPLIB_bufParams2D_t bufParamsIn  = TISP_toDsplibBufParams2D<Tin>(_in);
         DSPLIB_bufParams2D_t bufParamsOut = TISP_toDsplibBufParams2D<Tout>(_out);

         /******************************************************************************/
         /* Validate parameters before init                                            */
         /******************************************************************************/

         DSPLIB_STATUS status =
             DSPLIB_integerToBitField_init_checkParams(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);

         /******************************************************************************/
         /* Call init function from DSPLIB to set SE/SA params                         */
         /******************************************************************************/

         if (errorCtx.remapXLIBError(status, "DSPLIB_integerToBitField_init_checkParams")) {
            status = DSPLIB_integerToBitField_init(_handle.get(), &bufParamsIn, &bufParamsOut, &kerInitArgs);
            errorCtx.remapXLIBError(status, "DSPLIB_integerToBitField_init");
         }
      }
   }
}

template <typename Tin, typename Tout> void *IntegerToBitField<Tin, Tout>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename Tin, typename Tout> size_t IntegerToBitField<Tin, Tout>::getNumInputs() const noexcept { return 1; }

template <typename Tin, typename Tout> void *IntegerToBitField<Tin, Tout>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename Tin, typename Tout> size_t IntegerToBitField<Tin, Tout>::getNumOutputs() const noexcept { return 1; }

template <typename Tin, typename Tout>
void IntegerToBitField<Tin, Tout>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if (mode == kAddrModeIn) {
      _in.pBuf = addr.src[0];
   }
   if (mode == kAddrModeOut) {
      _out.pBuf = addr.dst[0];
   }

   if (mode == kAddrModeInOut) {
      _in.pBuf  = addr.src[0];
      _out.pBuf = addr.dst[0];
   }
}

template <typename Tin, typename Tout> void IntegerToBitField<Tin, Tout>::exec() noexcept
{
   DSPLIB_integerToBitField_exec(_handle.get(), _in.pBuf, _out.pBuf);
}

template class IntegerToBitField<uint8_t, uint8_t>;
template class IntegerToBitField<uint16_t, uint8_t>;
template class IntegerToBitField<uint32_t, uint8_t>;
template class IntegerToBitField<uint64_t, uint8_t>;
template class IntegerToBitField<int8_t, int8_t>;
template class IntegerToBitField<int16_t, int8_t>;
template class IntegerToBitField<int32_t, int8_t>;
template class IntegerToBitField<int64_t, int8_t>;

} // namespace DSPLIB
} // namespace TISP
