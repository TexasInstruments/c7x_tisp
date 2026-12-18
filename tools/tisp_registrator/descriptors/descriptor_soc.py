"""
SoC descriptors — the target hardware parameters of each supported SoC.

The single source of truth for L2/L2AUX/DDR/OCRAM layout, alignment and vector
width, shared by codegen and the memory planner. Pure data, free of TVM
dependencies.
"""


# Each SOC reserves an auxiliary L2 block ("l2aux_size", region name in
# "sdk_l2aux_region", base address in "l2aux_base") exclusively for the three
# TISP runtime arenas (twiddle + handle + node):
#   L2AUXSRAM origin = l2aux_base
#   L2AUXSRAM length = l2aux_size
# It is therefore NOT part of the l2sram_size available to the signal chain, and
# the arenas no longer compete with signal-chain buffers for L2SRAM.
#
# Hardware layout per SoC:
# - AM275 / j722s: 2.25 MB physical L2 is divided into 2 MB of L2SRAM (0x7E000000)
#   plus the 256 KB aux block contiguous at 0x7E200000.
# - AM62D / AM62A: 1 MB of L2SRAM (0x7E000000) with the 256 KB aux block at
#   0x7F000000 matching TI SDK reference linkers (am26d_linker/linker.cmd).
#
# The arenas are sized to fill the block exactly in both configurations — see
# C7xL2Planner.twiddle_arena_size / node_arena_size:
#   with FFT:    twiddle 32 KB + handle 128 KB + node  96 KB     = 256 KB
#   without FFT: twiddle  0  B + handle 128 KB + node 128 KB     = 256 KB
# Changing a SOC's l2aux_size requires re-deriving those arena sizes to match.
# Every SOC below explicitly declares its own l2aux_base and l2aux_size.

SOC_CONFIGS = {
    "j722s": {
        "core": "C75",
        "has_ddr": True,
        "l2sram_base": 0x7E000000,
        "l2sram_size": 0x200000,          # 2 MB (2048 * 1024 bytes)
        "sdk_l2_region": "L2SRAM",
        "sdk_l2aux_region": "L2AUXSRAM",
        "l2aux_base": 0x7E200000,         # 256 KB — TISP arenas at 0x7E200000
        "l2aux_size": 0x40000,            # 256 KB — TISP arenas, above L2SRAM
        "ddr_allocated_start": 0xA3000000,
        "ddr_size": 64 * 1024 * 1024,      # 64 MB
        "ddr_space_size": 0x6000000,       # 96 MB
        "l3_max_size": 0x6000000 - 0x1000, # max l3_size: C7X_DDR_SPACE region (ddr_space_size - 4 KB CIO)
        "default_stack": 0x400000,         # 4 MB
        "default_heap": 0x400000,          # 4 MB
        "soc_alignment": 32,               # buffer alignment; formulas: soc_alignment
        "soc_circular_alignment": 512,     # C7x SE circular block: 2^(CBK + 9) bytes, so 512 at the least
        "spill_region": "C7X_DDR_SPACE",
        "handle_arena_size": 128 * 1024,   # 128 KB — resident in L2AUX
        "vec_size_bytes": 32,              # C7524 - C7xv_256, 256-bit vector
    },
    "AM275": {
        "core": "C75",
        "has_ddr": False,
        "has_hyperram": True,
        "hyperram_base": 0x68000000,
        "hyperram_size": 0x04000000,             # 64 MB
        "sdk_hyperram_region": "HYPERRAM",
        "l2sram_base": 0x7E000000,
        "l2sram_size": 0x200000,                 # 2 MB — physical L2 is 2.25 MB (SDK C75_0_L2SRAM=0x240000);
                                                 # the top 256 KB (0x7E200000) is carved out as the L2AUX arena
                                                 # block, so L2SRAM and L2AUX are adjacent & non-overlapping
                                                 # (0x200000 + 0x40000 = 0x240000), matching j722s geometry.
        "sdk_l2_region": "C75_0_L2SRAM",
        # OCRAM layout follows the dspzeno_sdk app linker (am275x-evm c75ss0-0 linker.cmd):
        #   C75_0_OCRAM_ENTRY 0x80200000   64 B  _c_int00_secure (2 MB aligned boot entry)
        #   C75_0_OCRAM       0x80200040  ~2 MB  .text, .const, .cinit, heap, MMU tables
        #                                        and the TVM backing store (.ddr_state/.ddr_coeffs)
        #   C75_0_CIO_MEM     0x803FF000   4 KB  CIO
        # HYPERRAM/C75_1_OCRAM are not used for .text (HYPERRAM is not execute-mapped).
		"sdk_l2aux_region": "C75_0_L2AUXSRAM",
		"l2aux_base": 0x7E200000,         # 256 KB — TISP arenas at 0x7E200000
		"l2aux_size": 0x40000,            # 256 KB — TISP arenas, carved from the 2.25 MB L2
        "sdk_ocram_region": "C75_0_OCRAM",       # backing store region for sublinker
        "ocram_backing_budget": 0x100000,        # 1 MB — default l3_size. C75_0_OCRAM (~2 MB) is
                                                 # shared with .text/.const/.cinit/heap/MMU tables, so
                                                 # the backing store gets what is left after those.
        "ocram_size": 0xC0000,                   # 768 KB — legacy field, kept for compat
        "l3_max_size": 0x1FEFC0,                 # ~2 MB — max l3_size: full SDK C75_0_OCRAM region
                                                 # (0x80200040, 2 MB - 64 B entry - 4 KB CIO), which
                                                 # the backing store shares with .text/.const/heap/MMU.
        "default_stack": 0x20000,                # 128 KB
        "default_heap": 0x20000,                 # 128 KB
        "soc_alignment": 32,                     # buffer alignment; formulas: soc_alignment
        "soc_circular_alignment": 512,           # C7x SE circular block: 2^(CBK + 9) bytes, so 512 at the least
        "spill_region": "C75_0_OCRAM",           # arena spillover → backing store region
        "test_io_region": "HYPERRAM",            # test harness full-run output (.testOutData)
        "l2io_region": "C75_0_OCRAM",            # test harness per-frame I/O buffer (.l2ioData), kept out of L2
        "handle_arena_size": 128 * 1024,   # 128 KB — resident in L2AUX
        "vec_size_bytes": 32,                    # C7524 - C7xv_256, 256-bit vector
    },
    "AM62A": {
        "core": "C75",
        "has_ddr": True,
        "l2sram_base": 0x7E000000,
        "l2sram_size": 0x100000,          # 1 MB (1024 * 1024 bytes)
        "sdk_l2_region": "L2SRAM",
        "sdk_l2aux_region": "L2AUXSRAM",
        "l2aux_base": 0x7F000000,         # 256 KB — TISP arenas at 0x7F000000
        "l2aux_size": 0x40000,            # 256 KB
        "ddr_allocated_start": 0xA3000000,
        "ddr_size": 64 * 1024 * 1024,      # 64 MB
        "ddr_space_size": 0x4000000,       # 64 MB
        "l3_max_size": 0x4000000 - 0x1000, # max l3_size: C75X_DDR_SPACE region (ddr_space_size - 4 KB CIO)
        "default_stack": 0x100000,         # 1 MB
        "default_heap": 0x100000,          # 1 MB
        "soc_alignment": 32,               # buffer alignment; formulas: soc_alignment
        "soc_circular_alignment": 512,     # C7x SE circular block: 2^(CBK + 9) bytes, so 512 at the least
        "spill_region": "C75X_DDR_SPACE",
        "handle_arena_size": 128 * 1024,   # 128 KB — resident in L2AUX
        "vec_size_bytes": 32,              # C7504 - C7xv_256, 256-bit vector
    },
    "AM62D": {
        "core": "C75",
        "has_ddr": True,
        "l2sram_base": 0x7E000000,
        "l2sram_size": 0x100000,          # 1 MB (1024 * 1024 bytes)
        "sdk_l2_region": "L2SRAM",
        "sdk_l2aux_region": "L2AUXSRAM",
        "l2aux_base": 0x7F000000,         # 256 KB — TISP arenas at 0x7F000000 (from reference linker)
        "l2aux_size": 0x40000,            # 256 KB
        "ddr_allocated_start": 0xA3000000,
        "ddr_size": 64 * 1024 * 1024,      # 64 MB
        "ddr_space_size": 0x6000000,       # 96 MB (same as TISP)
        "l3_max_size": 0x02DEF000,         # ~46 MB — max l3_size: C7X_DDR_SPACE region as hard-coded in
                                            # AM62D_sdk_lnk.cmd.template (0x99C11000 up to the DM R5F at 0x9CA00000)
        "default_stack": 0x100000,         # 1 MB
        "default_heap": 0x100000,          # 1 MB
        "soc_alignment": 32,               # buffer alignment; formulas: soc_alignment
        "soc_circular_alignment": 512,     # C7x SE circular block: 2^(CBK + 9) bytes, so 512 at the least
        "spill_region": "C7X_DDR_SPACE",
        "l2io_region": "C7X_DDR_SPACE",    # test harness per-frame I/O buffer (.l2ioData), kept out of L2
        "handle_arena_size": 128 * 1024,   # 128 KB — resident in L2AUX
        "vec_size_bytes": 32,              # C7504 - C7xv_256, 256-bit vector
    },
}
