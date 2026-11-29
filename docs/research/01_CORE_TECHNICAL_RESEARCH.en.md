# Core technical research for a native PEPEPOW Windows/Linux miner

[Traditional Chinese original](01_CORE_TECHNICAL_RESEARCH.md) · [Current development status](../DEVELOPMENT_STATUS.md) · [Research verification ledger](../RESEARCH_LEDGER.md)

> English translation of the historical research snapshot, not a current implementation or acceptance report. The original's chat-specific citation markers cannot be resolved on GitHub; the original is preserved, and traceable research entry points are provided below. Subsequent source corrections and decisions in the research ledger, source audit and roadmap take precedence. Evidence labels below reflect the original report, not a new verification.

## Key research findings

**[Verified fact]** The mandatory HooHash V110 mainnet hard fork in PEPEPOW activates at height `4,354,200`. Core's `src/chainparams.cpp` sets `consensus.nHoohashHeight = 4354200`; the v2.9.0.2 release (commit `37d01de`) also identifies this height as the mandatory upgrade point. Subsequently, v2.9.0.4 (commit `c1394e6`) introduced OpenLibm and stricter floating-point compilation settings for HooHash FP64 consistency, showing that cross-platform floating-point reproducibility is a consensus issue, not merely a performance optimization.

**[Verified fact]** Actual PoW dispatch also depends on the block header's `nVersion`: `0x4000` is `HOOHASHV110_BIT`, and `0x8000` denotes XelisV2. Core's `GetPOWHash()` serializes the entire **80-byte block header** before calling `hoohashv110()` on the HooHash path. Engineering should therefore not switch algorithms solely at a block height, but correctly write the version supplied by the pool into the header and use Core behavior as the ultimate oracle.

**[Verified fact]** PEPEPOW HooHash V110 is not a drop-in replacement for upstream Hoosat HooHash. PEPEPOW Core's `src/crypto/hoohash/hoohash.c` explicitly identifies its adaptation from Hoosat's `hoohash` commit `9634f11410a2d71be21086e813263fa007fb6810`; the current PEPEPOW specification uses a Bitcoin-derived 80-byte header, four-byte nonce, and PEPEPOW-specific matrix-seed rules.

## HooHash V110 implementation specification

**[Verified fact]** The PEPEPOW header is exactly 80 bytes: `nVersion` at offset 0, prevhash at 4, Merkle root at 36, `nTime` at 68, `nBits` at 72, and `nNonce` at 76. Integer fields use little-endian Bitcoin-derived header serialization. The Core HooHash function returns an all-`0xff` failure value for non-80-byte inputs, so the miner's header builder must enforce the exact length as an invariant.

**[Verified fact]** The high-level flow can be specified as follows:

```text
header80 = serialize(version, prevhash, merkle_root, ntime, nbits, nonce)

firstPass  = BLAKE3(header80)

seedHeader = header80
seedHeader[76:80] = 0x00000000
matrixSeed = BLAKE3(seedHeader)

matrix = GenerateMatrix(matrixSeed)          // 64 x 64 FP64
nonce  = LE32(header80[76:80])

mixed = MatrixTransform(
    matrix,
    firstPass,
    nonce,
    PEPEPOW_V110_constants
)

finalRaw = BLAKE3(mixed)
powHash  = reverse32(finalRaw)

return powHash
```

The Core matrix PRNG uses a xoshiro state derived from the seed. The matrix is 64×64; random values are normalized by `UINT32_MAX` and multiplied by 1,000,000. Computation includes FP64 nonlinear transforms such as `sin`, `cos`, `exp`, and `sqrt`. The nonce path uses `nonce & 0xff`, and consensus constants include a `0.0001` divider and `1234` multiplier. These details must be reproduced bit for bit, not replaced with mathematically equivalent expressions that change evaluation order.

**[Verified fact]** `SafeComplexTransform` has a particularly important consensus behavior: `transformedValue` is computed first. If NaN or Inf is subsequently found, the input is scaled, but **the original transformedValue is not recomputed**. Although this might appear to warrant a programming fix, the miner must preserve current consensus semantics in both GPU kernels and CPU rewrites.

**[Inference]** FP64 determinism, not BLAKE3, is the greatest HooHash engineering risk. The official Core specification specifically requires avoiding fast math, FMA contraction and excess precision, and a later release introduced OpenLibm. CUDA, OpenCL, HIP, MSVC and GCC/Clang therefore require stage-by-stage differential tests, not merely comparisons of average hashrate. Recommended CPU compilation restrictions include `-fno-fast-math`, `-ffp-contract=off`, `-fexcess-precision=standard`, `-mno-fma` and `-mno-fma4`; SSE2 floating-point execution is also recommended on x86-64.

## Stratum, difficulty and share compatibility

**[Verified fact]** `pool-pepepow` uses a typical Stratum V1 JSON-RPC workflow, including at least `mining.subscribe`, `mining.authorize`, `mining.set_difficulty`, `mining.notify` and `mining.submit`. The subscribe response returns subscription details, `extranonce1` and `extranonce2_size`. Authorization splits `wallet.worker`. Notify parameters are ordered as `job_id, prevhash, coinb1, coinb2, merkle_branch, version, nbits, ntime, clean_jobs`.

A representative wire flow is:

```json
{"id":1,"method":"mining.subscribe","params":[]}
{"id":2,"method":"mining.authorize","params":["WALLET.worker","x"]}
{"id":null,"method":"mining.set_difficulty","params":[DIFFICULTY]}
{"id":null,"method":"mining.notify","params":[
  "JOB_ID",
  "PREVHASH",
  "COINB1",
  "COINB2",
  ["MERKLE_BRANCH_0"],
  "VERSION",
  "NBITS",
  "NTIME",
  true
]}
{"id":3,"method":"mining.submit","params":[
  "WALLET.worker",
  "JOB_ID",
  "EXTRANONCE2",
  "NTIME",
  "NONCE"
]}
```

**[Verified fact]** The PEPEPOW pool's prevhash wire encoding is not a simple reversal of all 32 bytes. `format_prevhash_for_stratum()` splits the 64 hexadecimal characters into eight four-byte words and reverses the bytes within each word. This is an endian trap that can make every share invalid even when the job builder appears correct.

**[Verified fact]** The PEPEPOW pool's Stratum difficulty baseline is particularly important. The pool source defines:

```text
D1_PEPEPOW =
0000ffff00000000000000000000000000000000000000000000000000000000

share_target = floor(D1_PEPEPOW / difficulty)
```

The same source notes that using the common Bitcoin Stratum diff-1 baseline incorrectly would make the threshold **65,536 times** stricter. It also defines `MANUAL_SHARE_DIFFICULTY_WIRE_SCALE = 65536.0`. Generic Bitcoin difficulty helpers should therefore not be reused directly. (See the later ledger for the distinction between wire scaling, floating-point rounding and the target calculation.)

**[Verified fact]** The actual pool uses Stratum error code `23` and `"Low difficulty share"` for low-difficulty rejection. It also classifies current, previous, unknown and stale jobs and implements a duplicate window. A production miner therefore needs an explicit generation/state machine for difficulty updates, job swaps, `clean_jobs`, submission queues and nonce scheduling, rather than allowing multiple GPUs to share mutable job structures directly.

## Existing miners and licensing comparison

| Project | HooHash V110 / PEPEPOW | CPU | NVIDIA | AMD | Windows | Linux | License and engineering value |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `edisontw/pepepow-miner` | A reliable public-source review was not possible at the time of this research | Unverified | Unverified | Unverified | Unverified | Unverified | Source snapshot required; do not infer architecture without source |
| HTN Miner | Used in real PEPEPOW mining | AVX2 CPU | CUDA | HIP/ROCm | Native Windows not a primary target; WSL possible | Yes | Best suited as a black-box performance/interoperability baseline; public page listed `hoo_cpu`, `hoo_gpu`, `hoo_gpu_amd` |
| Hoosat `hoominer` | `pepepow` mode | Yes | PEPEPOW CUDA marked NO | OpenCL YES | No reliable native Windows source base established | Yes | Repository described as closed source; suitable for protocol/result comparison, not a maintainable fork base |
| `MattF42/pepew-cpu-miner` | v4.4.2 added `hoohash-pepew` | Yes | Not a primary focus | Not a primary focus | Mainly not native Windows | Yes | GPLv2; useful CPU pipeline, Stratum and CLI reference; direct integration carries GPL obligations |
| `tpfuemp/ccminer-tpfuemp` | `hoohash` / `hoohashv110` / `pepepow` aliases | No | CUDA | No | VS2022 + CUDA | Yes | Valuable open-source NVIDIA reference; LICENSE includes GPLv3 and third-party terms; direct forks should plan for GPLv3-family distribution and a per-file audit |

**[Verified fact / licensing risk]** PEPEPOW Core's `hoohash.c` header identifies MIT licensing but also cites a specific HoosatNetwork/hoohash source commit. The upstream public licensing information was described as GPLv3-or-later in this historical research. This is not a legal conclusion, but establishes a provenance question: a Core MIT header alone is not sufficient to assume that all derived implementations can use a permissive or proprietary license without a commit-level lineage and per-file audit. See the subsequent ledger and source audit for corrections to the historical licensing description.

## Golden test vectors and validation strategy

**[Verified fact]** The official Core HooHash specification recommends fixed `hdr80 + expected digest` known-answer tests (KATs) to prevent an incorrect miner from starting. For a new miner, comparing only the final 32-byte hash is not enough for diagnostic purposes: endian errors, matrix-seed errors, FP64 differences and final reversal can obscure the source of a mismatch.

**[Recommended specification]** The golden vector suite should preserve at least `header80`, parsed header fields, `firstPass`, `matrixSeed`, IEEE-754 binary64 bit patterns for selected matrix cells, nonce, intermediate matrix-transform output, `finalRaw`, byte-reversed `powHash`, `nBits → networkTarget`, `shareTarget` at a specified Stratum difficulty, and expected Boolean results of `powHash <= shareTarget` and `powHash <= networkTarget`. Vectors should cover nonces 0, 1, 255, 256 and `0xffffffff`, real mainnet blocks, pool-accepted shares and constructed boundary cases.

**[Research gap]** The upstream documents and Core source available at the time established the algorithm flow, but the research did not find a stable public corpus of complete 80-byte headers, all intermediate values and final digests suitable for formal release KATs. Do not invent vectors. The first engineering milestone should generate and freeze a versioned corpus using the current PePe-core reference binary, followed by differential validation of CPU scalar, CUDA and OpenCL/HIP implementations. Core's 80-byte input, matrix seed and output reversal are authoritative generation conditions.

The mock pool should be implemented independently of the miner's share validator. Test TCP fragmentation, multiple JSON frames per packet, `set_difficulty`/notify races, `clean_jobs=true`, previous-job grace windows, duplicate shares, low-difficulty shares, disconnect/reconnect, TLS failure, pool failover and delayed submit responses. Sharing the same target or endian helper between miner and mock server could allow both to be wrong while tests still pass.

## Main technical risks and recommended approach

The highest risks, in order, are **cross-backend FP64 inconsistency, using the upstream HooHash preimage incorrectly, a 65,536-fold Stratum diff-1 error, prevhash/header endian errors, clean-jobs races, overlapping GPU nonce ranges, and GPL/provenance questions**. The first four can cause a miner to display hashrate while the pool rejects almost every share. FP64 failures may occur only on particular GPU architectures or compiler flag combinations. Core and pool source establish that these behaviors are protocol/consensus-sensitive.

The recommended architecture is not a direct fork of one existing miner:

```text
CLI / Config / Telemetry
          │
     Pool Manager
   reconnect / failover
          │
    Stratum V1 Codec
          │
   Immutable Job State
          │
 PEPEPOW Job Builder
 coinbase / merkle / endian
 header80 / targets
          │
 ┌────────┴───────────┐
 │                    │
CPU Reference      Work Scheduler
scalar oracle           │
                  ┌─────┼─────────┐
                  │     │         │
                AVX2   CUDA   OpenCL/HIP
                  │     │         │
                  └─────┴─────────┘
                        │
                Local Share Validator
                        │
                    Submit Queue
```

**[Recommendation]** First complete a scalar CPU reference, header builder, target/difficulty handling and Stratum client fully aligned with PePe-core. Then add CUDA and require sampled or complete independent CPU verification of GPU nonce results (the later adopted decision requires every candidate). Add AMD OpenCL/HIP third, then optimize AVX2, constant-memory matrix placement, nonce batching and kernel occupancy. This separates consensus correctness from performance and avoids debugging endian, FP64 and Stratum issues simultaneously inside a GPU kernel.

If the goal is the quickest usable NVIDIA Windows/Linux version and GPLv3 distribution is acceptable, `ccminer-tpfuemp` is the shortest proposed fork path because it publicly lists PEPEPOW/HooHashV110 aliases and Windows CUDA/Linux build foundations.

For long-term control over Windows/Linux, CPU/NVIDIA/AMD, multi-pool compatibility and licensing strategy, a more robust approach is to build the host, Stratum, job builder and GPU backends independently, using **PePe-core as consensus oracle, pool-pepepow as Stratum oracle, and existing miners as performance/interoperability baselines**. This decouples future Core consensus changes, pool protocol changes and GPU backends and facilitates CI KATs and backend differential tests.

## Research deliverable

This document translates the original engineering research, including source paths, commits, algorithm pseudocode, Stratum messages, reuse/license analysis, golden-vector schema, mock-pool test matrix, risk ranking and implementation order.

## Traceable source entry points

- [PEPEPOW Core](https://github.com/MattF42/PePe-core) and [pinned historical Core specification](https://github.com/MattF42/PePe-core/blob/38e801428688dfd0aee272b4a91819ac1a13ab4e/doc/hoohash_spec.md).
- [PEPEPOW pool](https://github.com/edisontw/pool-pepepow) and [pinned historical pool source](https://github.com/edisontw/pool-pepepow/tree/c1298d7b40e5e9fd39f76af179c6e10a1c313147).
- [Hoosat HooHash source revision](https://github.com/HoosatNetwork/hoohash/tree/9634f11410a2d71be21086e813263fa007fb6810).
- [HTN Miner](https://htn.foztor.net/), [Hoominer](https://github.com/HoosatNetwork/hoominer), [pepew-cpu-miner](https://github.com/MattF42/pepew-cpu-miner), [ccminer-tpfuemp](https://github.com/tpfuemp/ccminer-tpfuemp).
- [Research ledger](../RESEARCH_LEDGER.md), [G0 source audit](../G0_SOURCE_AUDIT.md), [provenance and licensing assessment](../sources/G0_PROVENANCE_LICENSE_ASSESSMENT.md).

These entry points do not reconstruct every original citation. Competitor capabilities and historical statements have not been refreshed for this translation.
