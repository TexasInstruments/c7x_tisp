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
 *  If every channel of an output has the same delay (checked once per output in the
 *  constructor, and only for numChannels > 1), all channels of that output share one
 *  read offset and its read-out collapses into a single 2-D transfer, mirroring the
 *  write-in. Otherwise that output uses the per-channel read-outs.
 *
 *  @par Multiple outputs
 *  With @ref DelayDruConfig::multiOutput set, the node has @ref DelayDruConfig::numOutputs
 *  outputs, each the same size as the input. The write-in runs once per frame; the
 *  read-out then runs once per output, from the same ring, to that output's buffer and
 *  with that output's own per-channel delays. The delay table is
 *  `pDelaySamples[numOutputs][numChannels]` (row-major), so one output can use the same
 *  delay on all channels while another uses a different delay on each channel.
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
 * <b>Runtime Control Philosophy:</b>
 * The DelayDru node supports updating its delays at runtime via @ref DelayDru::setParams without reconstructing
 * the node. The ring is sized at construction, so a new delay can be at most @ref DelayDru::maxRuntimeDelay.
 */
enum class DelayDruParamId : uint16_t {
   kDelay       = 0, /**< kDelay: uint32_t delay in samples for every output and channel, numOutputs * numChannels
                          values, row-major [numOutputs][numChannels] (the layout of DelayDruConfig::pDelaySamples) */
   kDelayAll    = 1, /**< kDelayAll: one uint32_t delay in samples applied to every channel of every output.
                          setParams only; getParams returns the full table through kDelay. */
   kDelayOutput = 2  /**< kDelayOutput + k, k in [0, numOutputs): numChannels uint32_t delays in samples for output k
                          alone, the layout of one row of kDelay. The other outputs are not touched. setParams and
                          getParams. */
};

/**
 * @brief Construction-time (non-tunable) parameters of the @ref DelayDru node.
 *
 * @details Required; fixed for the node's lifetime.
 */
struct DelayDruConfig {
   uint32_t   *pDelaySamples = nullptr; /*!< Caller-owned delays in samples; required. Copied into the node at
                                            construction. Layout [numOutputs][numChannels], row-major (one row per
                                            output); with @ref multiOutput unset it is one row, [numChannels]. */
   bool        multiOutput   = false;   /*!< Enable multiple outputs. When false the node has exactly one output and
                                            @ref numOutputs is ignored. */
   uint32_t    numOutputs    = 1U;      /*!< Number of outputs when @ref multiOutput is set, 1 to @c kMaxDstAddr; must
                                            equal the number of output buffers. */
   DMARuntime *pDmaRuntime  = nullptr; /*!< The chain's shared DMA runtime, which owns the UDMA driver and the DRU
                                            channel this node runs on; must outlive the node. Required on the
                                            target, ignored on HOST_EMULATION. */
};

template <typename T> class DelayDru final : public VirtualOp {

   TISP_BufDesc2D _in;        /*!< Input buffer descriptor (L2, planar); @ref setAddr rebinds its pBuf */
   std::unique_ptr<TISP_BufDesc2D[]> _out; /*!< Output buffer descriptors [numOutputs] (L2, planar); @ref setAddr rebinds their pBuf */
   TISP_BufDesc2D _ring;      /*!< Ring state descriptor: caller-allocated, numChannels * _ringBytesPerCh bytes */
   std::unique_ptr<uint32_t[]> _delaySamples; /*!< Owned copy of the delay table [numOutputs][numChannels], row-major */
   std::unique_ptr<bool[]>     _uniformDelay; /*!< [numOutputs] true when numChannels > 1 and every channel of that output has
                                                   the same delay: the output shares one read offset, so its read-out is a
                                                   single SYNC_2D TR */

   size_t   _frameSamples;      /*!< Samples per channel per frame */
   size_t   _numChannels;       /*!< Number of channels */
   size_t   _numOutputs;        /*!< Number of outputs (1 unless DelayDruConfig::multiOutput) */
   uint32_t _maxDelay;          /*!< max over the whole delay table */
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

   /*!< Recompute _uniformDelay[k] for every output from _delaySamples. */
   void refreshUniformDelay() noexcept;

#if !defined(HOST_EMULATION)
   // ── DMA engine resources (target only) — shared DMARuntime channel, borrowed ──
   uint8_t             *_pCtx = nullptr; /*!< DmaUtils context of the shared DMARuntime (borrowed, not owned) */
   AlignedBuffer        _pTrMem;         /*!< Pre-built write-in TR (addr/daddr patched per frame) */
   AlignedBuffer        _pTrMemRead1D;   /*!< Pre-built SYNC_1D read-out TR, reused for every channel of every non-uniform output
                                              (addr/daddr patched per frame) */
   AlignedBuffer        _pTrMemRead2D;   /*!< Pre-built SYNC_2D read-out TR, reused for every uniform output (addr/daddr patched
                                              per frame) */
   int32_t              _chId = 0;       /*!< Shared DMARuntime channel id this node submits on (always 0) */

   // ── Transfer descriptor templates — built ONCE in the constructor (syncType,
   //    dmaDfmt, circProp, and the fixed transferDim counts/dims never change
   //    frame-to-frame). The constructor runs prepareTr ONCE per template into
   //    _pTrMem / _pTrMemRead1D / _pTrMemRead2D; exec() then only patches the two moving address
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

   // Read-out, circDir=SRC, icnt0=frameBytes. Both kinds are built once in the constructor, because
   // setParams can switch an output between them:
   //  - per-channel delays: one SYNC_1D TR per channel, channel-agnostic (only ioPointers move
   //    per channel/frame);
   //  - uniform delay (_uniformDelay[k]): one SYNC_2D TR for all channels of output k,
   //    icnt1=numChannels, source stride ringBytesPerCh, destination stride frameBytes.
   // _tpReadOutBulk is the template both are prepared from, one after the other.
   // No tiling, same CIRC1-safety rationale.
   DmaUtilsAutoInc3d_TransferProp _tpReadOutBulk;
   DmaUtilsAutoInc3d_TransferProp _tpReadOutTail; /*!< unused: kept zeroed, sicnt0==0 => skipped in exec() */

   /*!< Submit one pre-built TR on the shared runtime channel (id 0): patch the
        source/destination addresses in place (tr->addr/tr->daddr), then
        configure -> trigger -> wait -> deconfigure. `trMem` is one of the
        constructor-prepared buffers (_pTrMem / _pTrMemRead1D / _pTrMemRead2D). */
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
    * @param [in] pOutputs : Output buffer descriptors; one buffer per output (exactly one unless
    *                        DelayDruConfig::multiOutput), each with the input's width and height, rows packed.
    * @param [in] pStates  : State buffer descriptors; exactly one buffer, the NON-CACHEABLE DDR ring with one row per
    *                        channel (at least numChannels rows). Its @c pitchBytes must equal @ref ringBytes, and the
    *                        buffer must be aligned to it, as documented on the class.
    * @param [in] pConfig  : Construction-time parameters; required, with a non-null @c pDelaySamples (and, on the
    *                        target, a ready @c pDmaRuntime). With @c multiOutput, @c numOutputs must be 1 to
    *                        @c kMaxDstAddr and match the number of output buffers.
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
    * - index k: output buffer k (@ref _out) - managed by setAddr()
    *
    * @param[in]  index : Index of the output buffer (0 to numOutputs - 1)
    * @retval     void* : Pointer to the output buffer, or nullptr if the index is invalid
    */
   void *getOutputAddr(size_t index) const noexcept override;

   /**
    * @brief Get the number of input buffers (1).
    */
   size_t getNumInputs() const noexcept override;

   /**
    * @brief Get the number of output buffers (1, or DelayDruConfig::numOutputs with multiOutput).
    */
   size_t getNumOutputs() const noexcept override;

   /**
    * @brief Update _in / _out from addrs.src[0] / addrs.dst[0..numOutputs-1].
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
    * @brief Update the delays at runtime.
    *
    * The new delays take effect on the next @ref exec. They are read from the ring, which still holds the last
    * ring-size samples of input, so there is no cross-fade: a change steps the output. An output can switch
    * between equal and different delays across its channels; the read-out layout follows.
    *
    * @param [in] paramId  : Parameter ID, see @ref DelayDruParamId
    * @param [in] value    : For kDelay, numOutputs * numChannels uint32_t delays, row-major [numOutputs][numChannels];
    *                        for kDelayAll, one uint32_t applied to every channel of every output; for
    *                        kDelayOutput + k, numChannels uint32_t delays of output k only. Each delay is at
    *                        most @ref maxRuntimeDelay
    * @param [in] size     : Size of @p value in bytes: at least numOutputs * numChannels * sizeof(uint32_t) for
    *                        kDelay, at least sizeof(uint32_t) for kDelayAll, at least numChannels * sizeof(uint32_t)
    *                        for kDelayOutput + k
    * @param [in] errorCtx : Error context for reporting errors
    * @retval true         : Delays updated
    * @retval false        : Validation failed; the delays are unchanged
    */
   bool setParams(uint16_t paramId, void *value, size_t size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Retrieve the current delays.
    *
    * If the buffer is too small, it fails (returns `false`) and writes the required byte count into `*size`.
    *
    * @param [in]     paramId  : Parameter ID to query, kDelay or kDelayOutput + k, see @ref DelayDruParamId
    * @param [out]    value    : Buffer receiving numOutputs * numChannels uint32_t delays, row-major, for kDelay;
    *                            numChannels uint32_t delays of output k for kDelayOutput + k
    * @param [in,out] size     : In: capacity of @p value in bytes. Out: bytes required (numOutputs * numChannels *
    *                            sizeof(uint32_t) for kDelay, numChannels * sizeof(uint32_t) for kDelayOutput + k)
    * @param [in]     errorCtx : Error context for reporting errors
    * @retval true             : Delays retrieved
    * @retval false            : Failed to retrieve the delays
    */
   bool getParams(uint16_t paramId, void *value, size_t *size, ErrorCtxt &errorCtx) noexcept override;

   /**
    * @brief Largest delay @ref setParams accepts, in samples: ringSamplesPerCh - frameSamples.
    *
    * At least the largest delay given at construction; larger when the ring was rounded up to a power of two.
    */
   uint32_t maxRuntimeDelay() const noexcept;

   /**
    * @brief Execute one frame of the delay: write-in (circular DST) then, for each
    *        output, one read-out (uniform delay) or one per channel (circular SRC),
    *        then advance the ring write offset.  On HOST_EMULATION, runs the equivalent CPU ring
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
    * @param maxDelay     Maximum delay over the whole delay table (all outputs and channels).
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
