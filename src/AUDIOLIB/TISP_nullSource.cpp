// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "TISP_AUDIOLIB_common.hpp"
#include "common/TISP_bufDesc.hpp"
#include <TISP_nullSource.hpp>
#include <cstdio>

namespace TISP {
namespace AUDIOLIB {

//! [TISP::nullSource constructor]

template <typename T>
nullSource<T>::nullSource(const TISP_BufDescList *pInputs,
                          const TISP_BufDescList *pOutputs,
                          const char             *nodeName,
                          uint32_t                nodeId,
                          ErrorCtxt              &errorCtx)
    : _outputs{}, _numOutputs(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   // Buffer checks: no inputs, 1 to kMaxDstAddr outputs
   if (TISP_checkBufDescList<T>(pInputs, 0U, 0U, "nullSource constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, static_cast<size_t>(kMaxDstAddr), "nullSource constructor (outputs)",
                                errorCtx)) {
      _numOutputs = pOutputs->numBufs;

      for (size_t i = 0U; i < _numOutputs; i++) {
         _outputs[i] = pOutputs->pDesc[i].pBuf; // NOLINT(MISRA.PTR.ARITH)
      }

      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "numOutputs=%zu", _numOutputs);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, nullptr, pOutputs);
   }
}

template <typename T> void *nullSource<T>::getOutputAddr(size_t index) const noexcept
{
   return (index < _numOutputs) ? _outputs[index] : nullptr;
}

template <typename T> size_t nullSource<T>::getNumOutputs() const noexcept { return _numOutputs; }

//! [TISP::nullSource setAddr]
template <typename T> void nullSource<T>::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      for (size_t i = 0U; i < _numOutputs; i++) {
         _outputs[i] = addrs.dst[i];
      }
   }
}

template <typename T> void nullSource<T>::exec() noexcept
{
   // No operation is performed; the output buffers are left untouched
}

template class nullSource<float>;
template class nullSource<double>;
template class nullSource<int32_t>;

} // namespace AUDIOLIB
} // namespace TISP
