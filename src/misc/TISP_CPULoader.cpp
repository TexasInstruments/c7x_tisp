// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "TISP_profiler.hpp"
#include <TISP_CPULoader.hpp>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace misc {

namespace {

/**
 * @brief Reads the free running tick counter that times the wait loop.
 *
 * @details Reads the C7x time stamp counter on target; host emulation advances a software counter by one per read.
 *
 * @retval uint64_t : Current tick count
 */
inline uint64_t CPULoader_readTicks() noexcept
{
#ifndef HOST_EMULATION
   return TISP_PROFILE_READ;
#else
   static uint64_t hostTicks = 0U;

   hostTicks++;
   return hostTicks;
#endif
}

} // namespace

//! [TISP_CPULoader constructor]

CPULoader::CPULoader(const TISP_BufDescList       *pInputs,
                     const TISP_BufDescList       *pOutputs,
                     const CPULoaderTunableParams *pDefaultTunableParams,
                     const char                   *nodeName,
                     uint32_t                      nodeId,
                     ErrorCtxt                    &errorCtx)
    : _numCyclesPerBlock(0U)
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   // No element type: with zero buffers allowed, the template argument is never compared
   if (TISP_checkBufDescList<uint8_t>(pInputs, 0U, 0U, "CpuLoader constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<uint8_t>(pOutputs, 0U, 0U, "CpuLoader constructor (outputs)", errorCtx)) {

      if (pDefaultTunableParams == nullptr) {
         errorCtx.setNullPointerError("CPULoader constructor", "default params pointer pDefaultTunableParams is null");
      }
      else {
         (void) loadCycles(pDefaultTunableParams->numCyclesPerBlock, "CPULoader constructor", errorCtx);
      }
   }
}

//! [TISP_CPULoader constructor]

bool CPULoader::loadCycles(uint32_t numCyclesPerBlock, const char *funcName, ErrorCtxt &errorCtx) noexcept
{
   bool loaded = false;

   if (numCyclesPerBlock > kCPULoaderMaxCyclesPerBlock) {
      errorCtx.setInvalidParameterError(funcName, "numCyclesPerBlock above the maximum");
   }
   else {
      _numCyclesPerBlock = numCyclesPerBlock;
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "numCyclesPerBlock=%u", numCyclesPerBlock);
      loaded = true;
   }

   return loaded;
}

void CPULoader::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   /* the node has no buffers */
   (void) addrs;
   (void) mode;
}

void CPULoader::exec() noexcept
{
   const uint64_t waitTicks  = static_cast<uint64_t>(_numCyclesPerBlock);
   const uint64_t startTicks = CPULoader_readTicks();

   while ((CPULoader_readTicks() - startTicks) < waitTicks) {
      /* busy-wait: the tick read is a volatile counter access, so the loop is kept */
   }
}

bool CPULoader::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("CPULoader::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<CPULoaderParamId>(paramId)) {
      case CPULoaderParamId::kNumCyclesPerBlock: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("CPULoader::setParams", "Value size smaller than expected for "
                                                                      "kNumCyclesPerBlock");
         }
         else {
            uint32_t numCyclesPerBlock = 0U;
            (void) memcpy(&numCyclesPerBlock, value, sizeof(uint32_t));
            (void) loadCycles(numCyclesPerBlock, "CPULoader::setParams", errorCtx);
         }
         break;
      }
      case CPULoaderParamId::kAll: {
         if (size < sizeof(CPULoaderTunableParams)) {
            errorCtx.setInvalidParameterError("CPULoader::setParams", "Value size smaller than expected for kAll");
         }
         else {
            const CPULoaderTunableParams *pParams = static_cast<const CPULoaderTunableParams *>(value);
            (void) loadCycles(pParams->numCyclesPerBlock, "CPULoader::setParams", errorCtx);
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("CPULoader::setParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

bool CPULoader::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   if (size == nullptr) {
      errorCtx.setNullPointerError("CPULoader::getParams", "size pointer is null");
   }
   else if (value == nullptr) {
      errorCtx.setNullPointerError("CPULoader::getParams", "value pointer is null");
   }
   else {
      switch (static_cast<CPULoaderParamId>(paramId)) {
      case CPULoaderParamId::kNumCyclesPerBlock: {
         if (*size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("CPULoader::getParams", "Provided buffer size is too small for "
                                                                      "kNumCyclesPerBlock");
         }
         else {
            (void) memcpy(value, &_numCyclesPerBlock, sizeof(uint32_t));
         }
         *size = sizeof(uint32_t);
         break;
      }
      case CPULoaderParamId::kAll: {
         if (*size < sizeof(CPULoaderTunableParams)) {
            errorCtx.setInvalidParameterError("CPULoader::getParams", "Provided buffer size is too small for kAll");
         }
         else {
            CPULoaderTunableParams *pParams = static_cast<CPULoaderTunableParams *>(value);
            pParams->numCyclesPerBlock      = _numCyclesPerBlock;
         }
         *size = sizeof(CPULoaderTunableParams);
         break;
      }
      default:
         errorCtx.setInvalidParameterError("CPULoader::getParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

} // namespace misc
} // namespace TISP
