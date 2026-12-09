// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_AUDIOLIB_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_numericExceptionHandler.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace TISP {
namespace AUDIOLIB {

template <typename T>
NumericExceptionHandler<T>::NumericExceptionHandler(const TISP_BufDescList                        *pInputs,
                                                    const TISP_BufDescList                        *pOutputs,
                                                    const NumericExceptionHandlerTunableParams<T> *pDefaultTunableParams,
                                                    const char                                    *nodeName,
                                                    uint32_t                                       nodeId,
                                                    ErrorCtxt                                     &errorCtx)
    : _in{}, _out{}, _replaceValue{static_cast<T>(0)}, _replacedCount{0U}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("NumericExceptionHandler constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else if (!std::isfinite(pDefaultTunableParams->replaceValue)) {
      errorCtx.setInvalidParameterError("NumericExceptionHandler constructor", "replaceValue must be finite");
   }
   else {
      _replaceValue = pDefaultTunableParams->replaceValue;
   }

   if (TISP_checkBufDescList<T>(pInputs, 1U, 1U, "NumericExceptionHandler constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<T>(pOutputs, 1U, 1U, "NumericExceptionHandler constructor (outputs)", errorCtx)) {
      _in  = pInputs->pDesc[0];
      _out = pOutputs->pDesc[0];

      if (_in.isInterleave != _out.isInterleave) {
         errorCtx.setInvalidParameterError("NumericExceptionHandler constructor",
                                           "input and output interleave must match");
      }
      else if ((_in.width != _out.width) || (_in.height != _out.height)) {
         errorCtx.setInvalidParameterError("NumericExceptionHandler constructor",
                                           "input and output dimensions must match");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "width=%zu, height=%zu", _in.width,
                      _in.height);
      TISP_setNodeBufParams(&_nodeInfo.bufParams, pInputs, pOutputs);

      _handle = make_unique_handle<char>(sizeof(__SE_TEMPLATE_v1) + sizeof(__SA_TEMPLATE_v1));

      if (!_handle) {
         errorCtx.setMemoryError("NumericExceptionHandler constructor", "failed to allocate stream handle");
      }
      else {
         __SE_TEMPLATE_v1 se0Params = __gen_SE_TEMPLATE_v1();
         __SA_TEMPLATE_v1 sa0Params = __gen_SA_TEMPLATE_v1();

         using vec = typename c7x::make_full_vector<T>::type;

         // Row by row: tail lanes of a row read as zero (kept, not counted) and the SA0 store predicate drops
         // them from the output.
         se0Params.DIMFMT  = __SE_DIMFMT_2D;
         se0Params.VECLEN  = c7x::se_veclen<vec>::value;
         se0Params.ELETYPE = c7x::se_eletype<vec>::value;
         se0Params.ICNT0   = static_cast<uint32_t>(_in.width);
         se0Params.ICNT1   = static_cast<uint32_t>(_in.height);
         se0Params.DIM1    = static_cast<int32_t>(_in.pitchBytes / sizeof(T));

         sa0Params.DIMFMT = __SA_DIMFMT_2D;
         sa0Params.VECLEN = c7x::sa_veclen<vec>::value;
         sa0Params.ICNT0  = static_cast<uint32_t>(_out.width);
         sa0Params.ICNT1  = static_cast<uint32_t>(_out.height);
         sa0Params.DIM1   = static_cast<int32_t>(_out.pitchBytes / sizeof(T));

         *(static_cast<__SE_TEMPLATE_v1 *>(static_cast<void *>(_handle.get()))) = se0Params;
         *(static_cast<__SA_TEMPLATE_v1 *>(static_cast<void *>(_handle.get() + sizeof(__SE_TEMPLATE_v1)))) =
             sa0Params;
      }
   }
}

template <typename T> void *NumericExceptionHandler<T>::getInputAddr(size_t index) const noexcept
{
   return (index == 0) ? _in.pBuf : nullptr;
}

template <typename T> void *NumericExceptionHandler<T>::getOutputAddr(size_t index) const noexcept
{
   return (index == 0) ? _out.pBuf : nullptr;
}

template <typename T> size_t NumericExceptionHandler<T>::getNumInputs() const noexcept { return 1; }

template <typename T> size_t NumericExceptionHandler<T>::getNumOutputs() const noexcept { return 1; }

template <typename T> void NumericExceptionHandler<T>::setAddr(SetAddr_t &addr, SetAddrMode_t mode) noexcept
{
   if ((mode == kAddrModeIn) || (mode == kAddrModeInOut)) {
      _in.pBuf = addr.src[0];
   }
   if ((mode == kAddrModeOut) || (mode == kAddrModeInOut)) {
      _out.pBuf = addr.dst[0];
   }
}

template <typename T> void NumericExceptionHandler<T>::exec() noexcept
{
   using vec    = typename c7x::make_full_vector<T>::type;
   using vecInt = decltype(__classify(std::declval<vec>())); // int lanes for float, long lanes for double

   constexpr uint32_t elementCount = c7x::element_count_of<vec>::value;
   using laneInt                   = typename std::conditional<sizeof(T) == 4U, int32_t, int64_t>::type;
   static_assert(sizeof(vecInt) == (elementCount * sizeof(laneInt)), "unexpected __classify lane type");

   __SE_TEMPLATE_v1 se0Params = *(static_cast<__SE_TEMPLATE_v1 *>(static_cast<void *>(_handle.get())));
   __SA_TEMPLATE_v1 sa0Params =
       *(static_cast<__SA_TEMPLATE_v1 *>(static_cast<void *>(_handle.get() + sizeof(__SE_TEMPLATE_v1))));

   const uint32_t vecPerRow = static_cast<uint32_t>((_in.width + elementCount - 1U) / elementCount);
   const uint32_t numVecs   = vecPerRow * static_cast<uint32_t>(_in.height);

   vec    vReplace = (vec) _replaceValue; // NOLINT(MISRA.C_CAST)
   vecInt vZero    = (vecInt) 0;          // NOLINT(MISRA.C_CAST)
   vecInt vOne     = (vecInt) 1;          // NOLINT(MISRA.C_CAST)
   vecInt vTwo     = (vecInt) 2;          // NOLINT(MISRA.C_CAST)
   vecInt vRepAcc  = vZero;               // per-lane count of replaced samples

   T *pOutLocal = static_cast<T *>(_out.pBuf);

   __SE0_OPEN(_in.pBuf, se0Params);
   __SA0_OPEN(sa0Params);

#pragma MUST_ITERATE(1, , 1)
   for (uint32_t i = 0; i < numVecs; i++) {
      vec    vIn  = c7x::strm_eng<0, vec>::get_adv();
      vecInt vCls = __classify(vIn);

      __vpred isKeep = __or(__cmp_eq_pred(vCls, vZero), __cmp_eq_pred(vCls, vTwo)); // zero or normal

      vRepAcc = vRepAcc + __select(isKeep, vZero, vOne);

      __vpred vPredOut = c7x::strm_agen<0, vec>::get_vpred();
      vec    *vAddrOut = c7x::strm_agen<0, vec>::get_adv(pOutLocal);
      __vstore_pred(vPredOut, vAddrOut, __select(isKeep, vIn, vReplace));
   }

   __SE0_CLOSE();
   __SA0_CLOSE();

   // Padding lanes past the end of a row or buffer read as zero, so they are kept and never counted
   alignas(64) laneInt laneRep[elementCount];
   *(reinterpret_cast<vecInt *>(laneRep)) = vRepAcc; // NOLINT(MISRA.PTR.CAST)

   uint32_t reps = 0U;
   for (uint32_t k = 0; k < elementCount; k++) {
      reps += static_cast<uint32_t>(laneRep[k]);
   }
   _replacedCount += reps;
}

template <typename T>
bool NumericExceptionHandler<T>::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("NumericExceptionHandler::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<NumericExceptionHandlerParamId>(paramId)) {
      case NumericExceptionHandlerParamId::kReplaceValue:
      case NumericExceptionHandlerParamId::kAll: {
         const bool   isAll    = (static_cast<NumericExceptionHandlerParamId>(paramId) ==
                               NumericExceptionHandlerParamId::kAll);
         const size_t expected = isAll ? sizeof(NumericExceptionHandlerTunableParams<T>) : sizeof(T);

         if (size < expected) {
            errorCtx.setInvalidParameterError("NumericExceptionHandler::setParams",
                                              "Value size smaller than expected for replaceValue");
         }
         else {
            NumericExceptionHandlerTunableParams<T> params;
            (void) memcpy(&params, value, sizeof(T)); // replaceValue is the only field of the payload
            if (!std::isfinite(params.replaceValue)) {
               errorCtx.setInvalidParameterError("NumericExceptionHandler::setParams", "replaceValue must be finite");
            }
            else {
               _replaceValue = params.replaceValue;
            }
         }
         break;
      }
      case NumericExceptionHandlerParamId::kResetCounts: {
         if (size < 1U) {
            errorCtx.setInvalidParameterError("NumericExceptionHandler::setParams",
                                              "Value size smaller than expected for kResetCounts");
         }
         else {
            _replacedCount = 0U;
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("NumericExceptionHandler::setParams",
                                           "paramId is invalid or read-only");
         break;
      }
   }

   return errorCtx.isSuccess();
}

template <typename T>
bool NumericExceptionHandler<T>::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   if (size == nullptr) {
      errorCtx.setNullPointerError("NumericExceptionHandler::getParams", "size pointer is null");
   }
   else {
      const NumericExceptionHandlerParamId id = static_cast<NumericExceptionHandlerParamId>(paramId);

      if (id == NumericExceptionHandlerParamId::kReplacedCount) {
         if (value == nullptr) {
            errorCtx.setNullPointerError("NumericExceptionHandler::getParams", "value pointer is null");
         }
         else if (*size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("NumericExceptionHandler::getParams", "Value size smaller than expected");
         }
         else {
            (void) memcpy(value, &_replacedCount, sizeof(uint32_t));
         }
         *size = sizeof(uint32_t);
      }
      else if ((id == NumericExceptionHandlerParamId::kReplaceValue) || (id == NumericExceptionHandlerParamId::kAll)) {
         const size_t expected =
             (id == NumericExceptionHandlerParamId::kAll) ? sizeof(NumericExceptionHandlerTunableParams<T>) : sizeof(T);

         if (value == nullptr) {
            errorCtx.setNullPointerError("NumericExceptionHandler::getParams", "value pointer is null");
         }
         else if (*size < expected) {
            errorCtx.setInvalidParameterError("NumericExceptionHandler::getParams", "Value size smaller than expected");
         }
         else {
            NumericExceptionHandlerTunableParams<T> params;
            params.replaceValue = _replaceValue;
            (void) memcpy(value, &params, expected);
         }
         *size = expected;
      }
      else {
         errorCtx.setInvalidParameterError("NumericExceptionHandler::getParams", "Invalid paramId");
      }
   }

   return errorCtx.isSuccess();
}

template class NumericExceptionHandler<float>;
template class NumericExceptionHandler<double>;

} // namespace AUDIOLIB
} // namespace TISP
