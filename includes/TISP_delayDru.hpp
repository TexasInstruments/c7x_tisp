// Copyright (C) 2026 Texas Instruments Incorporated
//
// SPDX-License-Identifier: LicenseRef-TI-TFL

#pragma once

#include "TISP_ErrorCtxt.hpp"
#include "TISP_dmaRuntime.hpp"
#include "TISP_virtualOp.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

#if !defined(HOST_EMULATION)
#include "drivers/dmautils/src/dmautils_autoincrement_3d_priv.h"
#include <drivers/dmautils/dmautils.h>
#include <drivers/udma.h>
#endif

namespace TISP {

namespace misc {

/**
 *  @ingroup miscNode
 */

/**@{*/

/**
 *  \class DelayDru
 *  @brief TISP node that implements a multi-channel per-channel delay line
 *         entirely with DRU circular addressing.  Persistent delay state
 *         (the ring buffer) stays resident in DDR; no C7x compute runs.
 *  @tparam T : Supports float and double.
 *
 *  @details Each frame, the input frame (planar, [numChannels][frameSamples])
 *  is written into a per-channel circular ring in DDR at the current write
 *  offset (one 2-D transfer, circular on the destination side), then each
 *  channel's delayed output is read back out of the ring at
 *  `writeOff - delaySamples[c]` (one 1-D transfer per channel, circular on
 *  the source side).  The DRU's circular addressing hardware performs the
 *  wraparound -- no CPU/C7x arithmetic is needed on the data path.
 *
 *  If every channel has the same delay (checked once in the constructor, and
 *  only for numChannels > 1), all channels share one read offset and the
 *  read-out collapses into a single 2-D transfer, mirroring the write-in.
 *  Otherwise the per-channel read-outs are used.
 *
 *  Both the write-in transfer and every channel's read-out transfer run on
 *  the chain's shared @ref DMARuntime channel 0, configured/triggered/waited/
 *  deconfigured serially -- the same channel @ref DMAXfer "DMAXfer<1>" reuses
 *  for all of its transfers. The node opens no DRU channel of its own, so any
 *  number of DelayDru nodes in a chain costs one channel in total. This relies
 *  on the graph executing nodes serially: each transfer is waited on before
 *  exec() returns, so two nodes never have a TR in flight on the channel at
 *  once.
 *
 *  Unlike @ref DMAXfer, DelayDru does NOT use `dmaUtils::configure_channel()`
 *  (it hardcodes `circSize1=0` / `addrMode=LINEAR`, i.e. linear-only). The
 *  raw `DmaUtilsAutoInc3d_*` driver API is called directly so the write-in
 *  and read-out transfers can use circular addressing.
 *
 *  @par Ring sizing and alignment
 *  `ringSamplesPerCh` is the next power of two >= `frameSamples + maxDelay`
 *  (DRU circular addressing requires a power-of-two circular size).  The
 *  caller-allocated state (ring) buffer, `pStates`, must be:
 *    - sized `numChannels * ringBytesPerCh()` bytes (see @ref ringBytes),
 *    - aligned to `ringBytesPerCh` bytes, so that every per-channel block
 *      (ring base + c * ringBytesPerCh) is itself aligned to `ringBytesPerCh`
 *      and the DRU's circular address masking wraps correctly within each
 *      channel's block,
 *    - non-cacheable DDR (no CPU cache maintenance is applied to the ring;
 *      only `_in` / `_out`, which live in cacheable L2SRAM, are flushed).
 *
 *  @par HOST_EMULATION
 *  On PC, the DRU/UDMA driver is unavailable. `exec()` instead runs the
 *  identical ring math on the CPU (same as the PoC's `App_delayReference`),
 *  using the same caller-allocated ring buffer as plain heap memory.
 */
/**
 * @brief Construction-time (non-tunable) parameters of the @ref DelayDru node.
 *
 * @details Required; fixed for the node's lifetime.
 */
struct DelayDruConfig {
   uint32_t   *pDelaySamples = nullptr; /*!< Caller-owned array, one delay in samples per channel; required. Copied into
                                            the node at construction. */
   DMARuntime *pDmaRuntime  = nullptr; /*!< The chain's shared DMA runtime, which owns the UDMA driver and the DRU
                                            channel this node runs on; must outlive the node. Required on the
                                            target, ignored on HOST_EMULATION. */
};

template <typename T> class DelayDru final : public VirtualOp {

   TISP_BufDesc2D _in;        /*!< Input buffer descriptor (L2, planar); @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _out;       /*!< Output buffer descriptor (L2, planar); @ref setAddr rebinds its pBuf */
   TISP_BufDesc2D _ring;      /*!< Ring state descriptor: caller-allocated, numChannels * _ringBytesPerCh bytes */
   std::unique_ptr<uint32_t[]> _delaySamples; /*!< Owned copy of per-channel delay sizes [numChannels] */

   size_t   _frameSamples;      /*!< Samples per channel per frame */
   size_t   _numChannels;       /*!< Number of channels */
   uint32_t _maxDelay;          /*!< max(_delaySamples[0..numChannels-1]) */
   bool     _uniformDelay;      /*!< true when numChannels > 1 and every channel has the same delay: all channels
                                     share one read offset, so the read-out is a single SYNC_2D TR */
   size_t   _ringSamplesPerCh;  /*!< next_pow2(frameSamples + maxDelay) */
   size_t   _ringMask;          /*!< _ringSamplesPerCh - 1; ring offsets wrap with '& _ringMask' (the size is a power
                                     of two), avoiding a 64-bit remainder library call per frame */
   size_t   _ringBytesPerCh;    /*!< _ringSamplesPerCh * sizeof(T) */
   size_t   _writeOff;          /*!< Current ring write offset, in samples */

   // ── Values that are fixed once frameSamples/numChannels/ring sizing are
   //    known — computed exactly once in the constructor so exec() never
   //    recomputes them. ──
   std::unique_ptr<size_t[]> _chRingSampOff; /*!< Per-channel ring base offset, in samples: [c] = c * _ringSamplesPerCh */
   size_t   _frameBytes;      /*!< frameSamples * sizeof(T) */
   size_t   _frameBytesTotal; /*!< numChannels * _frameBytes */

   NodeInfo _nodeInfo; /*!< Node name, parameters, and ID */

   // ── Execution pipelines. Which one runs is decided once in the constructor from the delay
   //    values, so exec() is a plain call with no per-frame branching on the delay layout. Each
   //    is a complete frame: write-in, read-out, cache maintenance, write-offset advance. ──
   void (DelayDru::*_pExec)() = &DelayDru::execPerChannel; /*!< Pipeline selected by the constructor: execUniform or execPerChannel */

   /*!< Pipeline for equal delays on every channel: one read offset, one read-out transfer. */
   void execUniform() noexcept;

   /*!< Pipeline for per-channel delays: one read offset and one read-out transfer per channel. */
   void execPerChannel() noexcept;

#if !defined(HOST_EMULATION)
   // ── DMA engine resources (target only) — shared DMARuntime channel, borrowed ──
   uint8_t             *_pCtx = nullptr; /*!< DmaUtils context of the shared DMARuntime (borrowed, not owned) */
   AlignedBuffer        _pTrMem;         /*!< Pre-built write-in TR (addr/daddr patched per frame) */
   AlignedBuffer        _pTrMemRead;     /*!< Pre-built read-out TR, reused for every channel (addr/daddr patched per frame) */
   int32_t              _chId = 0;       /*!< Shared DMARuntime channel id this node submits on (always 0) */

   // ── Transfer descriptor templates — built ONCE in the constructor (syncType,
   //    dmaDfmt, circProp, and the fixed transferDim counts/dims never change
   //    frame-to-frame). The constructor runs prepareTr ONCE per template into
   //    _pTrMem / _pTrMemRead; exec() then only patches the two moving address
   //    fields (tr->addr / tr->daddr) in that pre-built TR memory and submits,
   //    so the structural prepareTr parse is lifted out of the per-frame hot
   //    loop while staying in the low-latency direct-TR path. ──
   DmaUtilsAutoInc3d_TrPrepareParam _trPrep; /*!< Used only for the one-time ctor prepareTr: channelId/trMemSize/numTRs=1 */

   // Write-in: one SYNC_2D TR, icnt0=frameBytes, icnt1=numChannels, circDir=DST,
   // circSize1=ringBytesPerCh. No burst tiling: a bulk+tail split is unsafe under CIRC1
   // because a tail pointer pushed past a channel-ring boundary masks to the next
   // channel's ring. _tpWriteInTail is retained (kept zeroed / sicnt0==0) so exec()'s
   // skip guard stays valid without further #ifdef churn.
   DmaUtilsAutoInc3d_TransferProp _tpWriteInBulk;
   DmaUtilsAutoInc3d_TransferProp _tpWriteInTail; /*!< unused: kept zeroed, sicnt0==0 => skipped in exec() */

   // Read-out, circDir=SRC, icnt0=frameBytes. Chosen once in the constructor:
   //  - per-channel delays: one SYNC_1D TR per channel, channel-agnostic (only ioPointers move
   //    per channel/frame);
   //  - uniform delay (_uniformDelay): one SYNC_2D TR for all channels, icnt1=numChannels,
   //    source stride ringBytesPerCh, destination stride frameBytes.
   // No tiling, same CIRC1-safety rationale.
   DmaUtilsAutoInc3d_TransferProp _tpReadOutBulk;
   DmaUtilsAutoInc3d_TransferProp _tpReadOutTail; /*!< unused: kept zeroed, sicnt0==0 => skipped in exec() */

   /*!< Submit one pre-built TR on the shared runtime channel (id 0): patch the
        source/destination addresses in place (tr->addr/tr->daddr), then
        configure -> trigger -> wait -> deconfigure. `trMem` is one of the
        constructor-prepared buffers (_pTrMem / _pTrMemRead). */
   void runPreparedTr(uint8_t *trMem, const void *src, void *dst) noexcept;
#endif

 public:
   const char          *getNodeName()     const noexcept override { return _nodeInfo.getNodeName();     }
   uint32_t             getNodeId()       const noexcept override { return _nodeInfo.getNodeId();       }
   const char          *getNodeParams()   const noexcept override { return _nodeInfo.getNodeParams();   }
   const NodeBufParams &getNodeBufParams() const noexcept override { return _nodeInfo.getNodeBufParams(); }

   /**
    * @brief Construct a DelayDru<T> node that runs on a shared @ref DMARuntime.
    *
    * The runtime must be constructed (and ready) before the node and outlive it. The node borrows its
    * DmaUtils context and runs on its channel 0; it opens and closes no DRU channel itself, so the runtime
    * must have been sized for at least one channel.
    *
    * @param [in] pInputs  : Input buffer descriptors; exactly one non-interleaved buffer
    *                        [numChannels][frameSamples] in L2, rows packed (pitch of one row). Its @c pBuf is the
    *                        initial input pointer, rebound later by @ref setAddr.
    * @param [in] pOutputs : Output buffer descriptors; exactly one buffer with the input's width and height, rows
    *                        packed.
    * @param [in] pStates  : State buffer descriptors; exactly one buffer, the NON-CACHEABLE DDR ring with one row per
    *                        channel (at least numChannels rows). Its @c pitchBytes must equal @ref ringBytes, and the
    *                        buffer must be aligned to it, as documented on the class.
    * @param [in] pConfig  : Construction-time parameters; required, with a non-null @c pDelaySamples (and, on the
    *                        target, a ready @c pDmaRuntime).
    * @param [in] nodeName : Name of the node
    * @param [in] nodeId   : ID of the node
    * @param [in] errorCtx : Error context for reporting constructor errors
    *
    * @throw None
    */
   DelayDru(const TISP_BufDescList *pInputs,
            const TISP_BufDescList *pOutputs,
            const TISP_BufDescList *pStates,
            const DelayDruConfig   *pConfig,
            const char             *nodeName,
            uint32_t                nodeId,
            ErrorCtxt              &errorCtx);

   /**
    * @brief Get the address of an input buffer.
    *
    * Buffer Address Mapping:
    * - index 0: input buffer (@ref _in) - managed by setAddr()
    *
    * @param[in]  index : Index of the input buffer (0)
    * @retval     void* : Pointer to the input buffer, or nullptr if the index is invalid
    */
   void *getInputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the address of an output buffer.
    *
    * Buffer Address Mapping:
    * - index 0: output buffer (@ref _out) - managed by setAddr()
    *
    * @param[in]  index : Index of the output buffer (0)
    * @retval     void* : Pointer to the output buffer, or nullptr if the index is invalid
    */
   void *getOutputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the number of input buffers (1).
    */
   size_t getNumInputs() const noexcept override;

   /**
    * @brief Get the number of output buffers (1).
    */
   size_t getNumOutputs() const noexcept override;

   /**
    * @brief Update _in / _out from addrs.src[0] / addrs.dst[0].
    *
    * Unlike DMAXfer (whose addresses are fixed at construction), DelayDru
    * keeps the ring write offset live across frames as internal state, so
    * updating the frame addresses via setAddr() between frames is meaningful.
    *
    * @param [in] addrs : Structure containing source and destination addresses
    * @param [in] mode  : Mode of address setting (input, output, or both)
    */
   void setAddr(SetAddr_t &addrs, SetAddrMode_t mode) noexcept override;

   /**
    * @brief Execute one frame of the delay: write-in (circular DST) then
    *        one read-out per channel (circular SRC), then advance the ring
    *        write offset.  On HOST_EMULATION, runs the equivalent CPU ring
    *        model instead.
    */
   void exec() noexcept override;

   /**
    * @brief Zero the DDR ring and reset the write offset to 0.
    */
   void cleanInternalBuffers() noexcept override;

   /**
    * @brief Size (in bytes) of the per-channel ring a caller must allocate
    *        for the state (ring) buffer, given `frameSamples`, the maximum per-channel
    *        delay, and `numChannels`. The caller must allocate
    *        `numChannels * ringBytes(...)` bytes total, aligned to the
    *        returned size (see class-level documentation).
    *
    * @param frameSamples Samples per channel per frame.
    * @param maxDelay     max(pDelaySamples[0..numChannels-1]).
    * @param numChannels  Number of channels (unused in the per-channel size
    *                     computation; kept for signature symmetry / future use).
    * @retval size_t      Per-channel ring size in bytes: next_pow2(frameSamples + maxDelay) * sizeof(T).
    */
   static size_t ringBytes(size_t frameSamples, uint32_t maxDelay, size_t numChannels);

   ~DelayDru();
};

// Explicit instantiation declarations — definitions are in TISP_delayDru.cpp.
extern template class DelayDru<float>;
extern template class DelayDru<double>;

/** @} */

} // namespace misc

} // namespace TISP
