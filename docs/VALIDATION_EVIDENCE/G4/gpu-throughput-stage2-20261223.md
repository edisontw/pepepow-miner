# GPU throughput stage 2 evidence

**Date:** 2026-12-23, Asia/Taipei. **Scope:** offline RTX 3060 `sm_86` full-digest
comparison on Windows. The Owner authorized at most 15 minutes of GPU work,
allowing the observed background clients and requiring a stop for new clients
or a clear rise in background utilization. No pool was contacted.

## Implementation

The opt-in `PEPEPOW_CUDA_EXACT_LUT_TESTS` target precomputes the strict simple
branch's binary64 terms for each matrix cell and nibble. Its 65,536 entries use
512 KiB in addition to the 32 KiB matrix. Zero nibbles skip transform evaluation
and still perform the original product and selector updates. On this generated
matrix path, a zero nibble makes the complex input the finite nonce remainder
and its nonnegative result contributes positive zero. The lookup preserves the
original multiplication order with FMA disabled. The strict target stays the
default. This stage measures an offline full-digest executable.

## Results

The [run result](gpu-throughput-stage2-result-20261223.json) reports 1,000,000
complete candidate digests matching the pinned Core/OpenLibm oracle. The frozen
400-template schedule has SHA-256 `6845c295…c8399ce821`; its matching digest
stream has SHA-256 `9f4c8b76…314a08b8`. The 4-, 8-, and 12-bit synthetic target
counts were 62,907, 3,957 and 250, with zero false negatives or positives.
Fixed KATs, uint32 boundaries, four 2,500-nonce templates and all paired
10,000-digest runs also matched. The strict helper was compared on those
focused and paired cases. The million-case comparison uses the independent
oracle and does not assert universal correctness.

Eight alternating pairs used the same 10,000-nonce header and CUDA event
boundaries. Median strict and candidate pipeline times were 77.350 ms and
73.904 ms. The median of the eight individual gains was 4.666%, with seven
positive pairs. The [summary](gpu-throughput-stage2-summary-20261223.json)
records the raw-file hashes. Pipeline timing includes preparation and the
candidate lookup build. It excludes host setup, allocation, transfers, oracle
work and output. It does not establish active miner, whole-session, accepted
work or pool-side rates. The digest kernel's reported resource model was 80
registers and 688 local bytes per thread, with 50% theoretical occupancy.
Achieved occupancy and energy were not measured.

## Reproduction and limits

The [run manifest](gpu-throughput-stage2-manifest-20261223.json) captures source,
toolchain, dependency, corpus, binary and CMake cache identities. The supervisor
verified the identities before and after execution and around each executable
invocation. Its 840-second limit completed in 393.52 seconds. Preflight observed
26 background client IDs and 0–1% utilization. No new client was observed, and
the maximum sampled idle utilization was 8%. The supervisor checks client IDs
during each GPU process and checks settled utilization between groups. WDDM
does not attribute total utilization to individual clients while the test runs.

Local raw transcripts, segments and telemetry are under
`build/gpu-throughput-20261223/supervised-run`. The exact scoped source bytes
used by this run are retained under
`build/gpu-throughput-20261223/stage2-source-snapshot`. Stage 3 changes the
working source after this run, so the stage 2 manifest intentionally fails
verification against the later source. Reconstruct the stage 2 source from the
snapshot and pinned base before verifying or rerunning it.

The run used `python -B tools/research/gpu_throughput_run.py --manifest
build/gpu-throughput-20261223/stage2-run-manifest.json --output
build/gpu-throughput-20261223/supervised-run --budget-seconds 840 --phase all
--run`. The output directory must be new. A new GPU run requires a fresh
resource agreement. The build used CUDA 13.3.73, MSVC 19.44.35230, CMake 4.5.1,
GCC 16.2.0 and the pinned Core/OpenLibm sources recorded in the manifest.
The initial Debug compiler probe failed with MSVC C1902. Configuring with
`CMAKE_TRY_COMPILE_CONFIGURATION=Release` succeeded. No formal gate or release
decision changed.
