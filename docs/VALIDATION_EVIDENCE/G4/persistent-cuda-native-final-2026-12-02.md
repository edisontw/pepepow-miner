# Persistent CUDA native validation on integrated main

**Recorded:** 2026-12-02 (Asia/Taipei)<br>
**Integrated main:** `ff6532b6e8b82ccfce285464a89768b76dbeb250`<br>
**CUDA source commit:** `3ec549bd89c18a9a0ef9bdd0e217934833ff9f34`<br>
**Scope:** Release rebuild and RTX 3060 validation of the integrated one-shot/persistent implementation. Stratum tests used a local mock only.

PR #78 is merged at `4b825db66d44db60f998649e6e35776a00aadb92` (head `38f7665c98e318d8b3baf26d36e5215975cedb96`; exact-head CI 9/9; Codex review found no issues). Comparing PR #79 merge `3ec549b` to current main `ff6532b` shows no changes in `tools`, `include`, `src`, CUDA tests, or root build logic; PR #80 added evidence only. The existing paired profile therefore covers the same product source tree.

## Toolchain and builds

The installed CUDA 13.3 path exposed `nvcc` 13.3.73 but lacked `include/crt/host_config.h`. A complete, version-matched local CUDA 13.3.1 overlay at `D:\Dev\pepepow-cuda-toolkit-13.3.1-overlay` supplied the compiler, CRT headers, runtime and driver libraries. The build used MSVC 19.44.35230, Windows SDK 10.0.26100, and `sm_86`; no mixed-version headers, compiler bypass, global PATH change, or driver update was used. The RTX 3060 reported driver 610.88 and 12 GiB.

- CUDA Release build completed for the device probe, bounded-search helper, digest stages, pinned-Core oracles, and test fixtures.
- Native Release `pepepow-live-miner.exe` built with MSYS2 UCRT64 GCC 16.2.0, CMake 4.5.1, pinned Core `bc08108ceccd957c79040dc7fedc1d56d8d47f97`, and OpenLibm `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`.
- An initial configure needed the UCRT64 runtime directories in that build process's PATH; adding them process-locally fixed compiler discovery. No project or global environment change was needed.
- The CUDA device probe returned `status=ok`: NVIDIA GeForce RTX 3060, compute capability 8.6, runtime and driver API 13.3.

## Validation results

| Check | Result |
| --- | ---: |
| Windows native Release CTest | 14/14 PASS |
| RTX 3060 focused CUDA CTest: device, stages/oracles, transform, bounded search, persistent lifecycle/cache | 9/9 PASS |
| RTX 3060 full digest corpus | 1/1 PASS; 10,005 complete 32-byte digests compared |
| Native miner localhost CUDA loopback, one-shot | PASS |
| Native miner localhost CUDA loopback, persistent | PASS |
| Existing Windows UCRT64 and WSL GPU-free IPC/lifecycle suites | 9/9 each, retained from the prior validation record |

The full digest corpus used pinned Core/OpenLibm, CUDA fast math disabled, and the required `--fmad=false --ftz=false --prec-div=true --prec-sqrt=true` flags. It covered fixed nonces 0, 6–8, and `UINT32_MAX`, plus four 2,500-nonce templates. The report and CPU/GPU transcript hashes are in [full-digest evidence](persistent-cuda-native-final-2026-12-02/full-digest-10000/full-digest-report.json).

The persistent-child CTest exercised repeated requests and 16 immediate sequential cache-hit requests, target-only reuse, header/job invalidation, fixed KATs, full digest checks, `UINT32_MAX`, invalid nonce-wrap rejection, bounded cancellation, protocol compatibility, shutdown, forced child termination, and child reinitialization. Cache outcomes were `miss, hit`, 16 rapid `hit`s, then `miss, hit, miss` across header/job transitions. The cancellation case returned `cancelled` after processing 2,560 of 10,000,000 nonces. Raw records: [persistent request report](persistent-cuda-native-final-2026-12-02/persistent-search/persistent-cuda-search.json), [bounded-search cases](persistent-cuda-native-final-2026-12-02/bounded-search/).

Both fresh native miner loopbacks produced nonce `00000000` and identical digest `b40d446bfa316d0dfe903e3e793c203c8a5459db275ef07ff671499fd8941a9c`. The miner-side CPU verification and a separate pinned-Core full 32-byte digest recheck passed in each mode; the localhost mock accepted both shares. Each run searched 128 hashes. Persistent telemetry recorded 21,383 µs helper recheck, 235 µs parent recheck, and 212 µs buffer cleanup / 11 µs event cleanup in this single sample. One-shot recorded 32,003 µs helper recheck and 243 µs parent recheck. See the [one-shot](persistent-cuda-native-final-2026-12-02/one-shot/summary.json) and [persistent](persistent-cuda-native-final-2026-12-02/persistent/summary.json) summaries and event streams.

One early test invocation passed the top-level KAT CLI where the helper requires the batch digest oracle; the helper failed closed with `verifier_unavailable` and no share was emitted. The successful rerun used the dedicated pinned-Core digest oracle built by the CUDA CMake project. No source change was needed.

## Paired benchmark and limits

The existing [two reversed-order RTX 3060 paired profiles](persistent-cuda-main-paired-2026-12-02.md) used the same product source tree as current main. Their short high-difficulty localhost samples remain workload-specific; they do not establish a general speedup or performance target. Candidate CPU verification is measured by the fresh loopbacks above, not inferred from those no-candidate rate profiles.

CUDA allocation failure was not fault-injected on hardware. Windows process-attributed VRAM and OS handle counts remain unmeasured; the device-wide VRAM sample is not process-specific. The recorded cancellation value is a single case, not a latency distribution. No public pool was contacted, no binary was distributed, no clock/power setting was changed, and no 24-hour soak was run. Formal G0–G5 gates, Distribution License Compliance, and ADR-0001 `Proposed` status are unchanged.

## Local build artifact provenance

These SHA-256 values identify the binaries used in this validation. They remain in external build directories and are not included in this evidence commit.

- `pepepow-live-miner.exe`: `b1b92e5968795b377188d3b8457aa93d584e1518413f735dc3a9343905d2a98b`
- `pepepow-cuda-hoohash-search.exe`: `015f0613f4208364ae14cd433d7db9acf3382946a1e7af2e2ab7864eb57cfd46`
- pinned-Core digest oracle: `3d9f91668deb887fdb2f2d8c26e9aded76a6d94ad04329f1312352895397c9d8`
- `pepepow-kat.exe`: `751e8f1c7f1046a6e923e75d9b994fd5b1cd91581ea3f244d673e2b0db8c9e02`
