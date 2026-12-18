// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#include "../common/TISP_bufDesc.hpp"
#include "../common/TISP_common.hpp"
#include "TISP_virtualOp.hpp"
#include <TISP_memoryBandwidthTest.hpp>
#include <cstdio>
#include <cstring>

namespace TISP {
namespace misc {

MemoryBandwidthTest::MemoryBandwidthTest(const TISP_BufDescList                 *pInputs,
                                         const TISP_BufDescList                 *pOutputs,
                                         const TISP_BufDescList                 *pStates,
                                         const MemoryBandwidthTestConfig        *pConfig,
                                         const MemoryBandwidthTestTunableParams *pDefaultTunableParams,
                                         const char                             *nodeName,
                                         uint32_t                                nodeId,
                                         ErrorCtxt                              &errorCtx)
    : _memArray{}, _blockCounter{}, _config{}, _tunableParams{}
{
   _nodeInfo.setName(nodeName);
   _nodeInfo.nodeId = nodeId;

   if (pConfig == nullptr) {
      errorCtx.setNullPointerError("MemoryBandwidthTest constructor", "build params pointer pConfig is null");
   }
   else if (pDefaultTunableParams == nullptr) {
      errorCtx.setNullPointerError("MemoryBandwidthTest constructor",
                                   "default params pointer pDefaultTunableParams is null");
   }
   else {
      _config        = *pConfig;
      _tunableParams = *pDefaultTunableParams;
   }

   // Buffer checks (skipped once an error is set): two state buffers
   if (TISP_checkBufDescList<uint8_t>(pInputs, 0U, 0U, "MemoryBandwidthTest constructor (inputs)", errorCtx) &&
       TISP_checkBufDescList<uint8_t>(pOutputs, 0U, 0U, "MemoryBandwidthTest constructor (outputs)", errorCtx) &&
       TISP_checkBufDescList<uint32_t>(pStates, 2U, 2U, "MemoryBandwidthTest constructor (states)", errorCtx)) {
      _memArray     = pStates->pDesc[0];
      _blockCounter = pStates->pDesc[1];

      if (_config.memSize < 1U) {
         errorCtx.setInvalidParameterError("MemoryBandwidthTest constructor", "memSize must be at least one");
      }
      else if (_memArray.width < _config.memSize) {
         errorCtx.setInvalidParameterError("MemoryBandwidthTest constructor",
                                           "memory array state is narrower than memSize");
      }
      else if ((_tunableParams.blockWriteCount < 1U) ||
               (_tunableParams.blockWriteCount > kMemoryBandwidthTestMaxBlockWriteCount)) {
         errorCtx.setInvalidParameterError("MemoryBandwidthTest constructor", "blockWriteCount is out of range");
      }
      else {
         /* Nothing to do here */
      }
   }

   if (errorCtx.isSuccess()) {
      // Initialize _params with the node parameters
      (void) snprintf(_nodeInfo.params.data(), _nodeInfo.params.size(), "memSize=%u", _config.memSize);

      cleanInternalBuffers();
   }
}

//! [TISP::MemoryBandwidthTest setAddr]
void MemoryBandwidthTest::setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept
{
   // the node has no input or output buffers
   (void) addrs;
   (void) mode;
}

void MemoryBandwidthTest::exec() noexcept
{
   const size_t       memSize         = _config.memSize;
   const uint32_t     blockWriteCount = _tunableParams.blockWriteCount;
   uint32_t          *pMemArray       = static_cast<uint32_t *>(_memArray.pBuf);
   volatile uint32_t *pBlockCounter   = static_cast<volatile uint32_t *>(_blockCounter.pBuf);

   // the volatile counter read in every pass keeps the compiler from merging the identical passes into one
   for (uint32_t pass = 0; pass < blockWriteCount; pass++) {
      const uint32_t value = *pBlockCounter;
      for (size_t i = 0; i < memSize; i++) {
         pMemArray[i] = value; // NOLINT(MISRA.PTR.ARITH)
      }
   }

   // unsigned arithmetic: the counter wraps from 0xFFFFFFFF to 0
   *pBlockCounter = *pBlockCounter + 1U;
}

bool MemoryBandwidthTest::setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept
{
   if (value == nullptr) {
      errorCtx.setNullPointerError("MemoryBandwidthTest::setParams", "value pointer is null");
   }
   else {
      switch (static_cast<MemoryBandwidthTestParamId>(paramId)) {
      case MemoryBandwidthTestParamId::kBlockWriteCount: {
         if (size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("MemoryBandwidthTest::setParams",
                                              "Value size smaller than expected for kBlockWriteCount");
         }
         else {
            uint32_t blockWriteCount = 0U;
            (void) memcpy(&blockWriteCount, value, sizeof(uint32_t));
            if ((blockWriteCount < 1U) || (blockWriteCount > kMemoryBandwidthTestMaxBlockWriteCount)) {
               errorCtx.setInvalidParameterError("MemoryBandwidthTest::setParams", "blockWriteCount is out of range");
            }
            else {
               _tunableParams.blockWriteCount = blockWriteCount;
            }
         }
         break;
      }
      case MemoryBandwidthTestParamId::kAll: {
         const MemoryBandwidthTestTunableParams *pParams = static_cast<const MemoryBandwidthTestTunableParams *>(value);
         if (size < sizeof(MemoryBandwidthTestTunableParams)) {
            errorCtx.setInvalidParameterError("MemoryBandwidthTest::setParams",
                                              "Value size smaller than expected for kAll");
         }
         else if ((pParams->blockWriteCount < 1U) ||
                  (pParams->blockWriteCount > kMemoryBandwidthTestMaxBlockWriteCount)) {
            errorCtx.setInvalidParameterError("MemoryBandwidthTest::setParams", "blockWriteCount is out of range");
         }
         else {
            _tunableParams.blockWriteCount = pParams->blockWriteCount;
         }
         break;
      }
      default:
         errorCtx.setInvalidParameterError("MemoryBandwidthTest::setParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

bool MemoryBandwidthTest::getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept
{
   if (size == nullptr) {
      errorCtx.setNullPointerError("MemoryBandwidthTest::getParams", "size pointer is null");
   }
   else {
      switch (static_cast<MemoryBandwidthTestParamId>(paramId)) {
      case MemoryBandwidthTestParamId::kBlockWriteCount: {
         if (value == nullptr) {
            errorCtx.setNullPointerError("MemoryBandwidthTest::getParams", "value pointer is null");
         }
         else if (*size < sizeof(uint32_t)) {
            errorCtx.setInvalidParameterError("MemoryBandwidthTest::getParams",
                                              "Provided buffer size is too small for kBlockWriteCount");
         }
         else {
            (void) memcpy(value, &_tunableParams.blockWriteCount, sizeof(uint32_t));
         }
         *size = sizeof(uint32_t);
         break;
      }
      case MemoryBandwidthTestParamId::kAll: {
         MemoryBandwidthTestTunableParams *pParams = static_cast<MemoryBandwidthTestTunableParams *>(value);
         if (pParams == nullptr) {
            errorCtx.setNullPointerError("MemoryBandwidthTest::getParams", "value pointer is null");
         }
         else if (*size < sizeof(MemoryBandwidthTestTunableParams)) {
            errorCtx.setInvalidParameterError("MemoryBandwidthTest::getParams",
                                              "Provided buffer size is too small for kAll");
         }
         else {
            pParams->blockWriteCount = _tunableParams.blockWriteCount;
         }
         *size = sizeof(MemoryBandwidthTestTunableParams);
         break;
      }
      default:
         errorCtx.setInvalidParameterError("MemoryBandwidthTest::getParams", "Invalid paramId");
         break;
      }
   }

   return errorCtx.isSuccess();
}

void MemoryBandwidthTest::cleanInternalBuffers() noexcept
{
   if (_memArray.pBuf != nullptr) {
      uint8_t *pState = static_cast<uint8_t *>(_memArray.pBuf);

      for (size_t row = 0; row < _memArray.height; row++) {
         (void) memset(&pState[row * _memArray.pitchBytes], 0,
                       _memArray.width * sizeof(uint32_t)); // NOLINT(MISRA.PTR.ARITH)
      }
   }
   if (_blockCounter.pBuf != nullptr) {
      uint8_t *pState = static_cast<uint8_t *>(_blockCounter.pBuf);

      for (size_t row = 0; row < _blockCounter.height; row++) {
         (void) memset(&pState[row * _blockCounter.pitchBytes], 0,
                       _blockCounter.width * sizeof(uint32_t)); // NOLINT(MISRA.PTR.ARITH)
      }
   }
}

} // namespace misc
} // namespace TISP
