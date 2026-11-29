# Next-generation PEPEPOW HooHash V110 mining software: architecture, GPU optimization and quality assurance

[Traditional Chinese original](02_ARCHITECTURE_PERFORMANCE.md) · [Current development status](../DEVELOPMENT_STATUS.md) · [Research verification ledger](../RESEARCH_LEDGER.md)

> English translation of the historical research snapshot. Recommendations and competitor capabilities describe the research at that time, not current implementation or acceptance. The original's chat-specific citation markers are not resolvable on GitHub; the original remains unchanged, with traceable source entry points below. Later source audits and adopted decisions take precedence.

## Key conclusions

PEPEPOW switched to HooHash V110 at mainnet height **4,354,200**. More importantly, PEPEPOW Core v2.9.0.4 adopted OpenLibm and stricter FP64 compilation settings because of floating-point reproducibility issues on Windows x64. The primary risk for a next-generation miner is not the GUI, Stratum or CUDA API itself, but whether **CPU/GPU, Windows/Linux, different compilers and math libraries can produce bit-exact consensus hashes**.

Hoosat's reference implementation indicates that HooHash primarily computes a 64×64 double matrix, a 64-element nibble vector, BLAKE3, and FP64 nonlinear functions such as sin, cos, exp, sqrt and floor selected according to accumulated state. It is not a conventional matrix multiplication problem that can simply be assigned to GEMM or Tensor Cores.

The most recommended product architecture in this research is:

**C++20 Mining Core + CUDA NVIDIA Backend + HIP AMD Backend + OpenCL compatibility Backend + Qt 6 GUI + CMake/Ninja.**

CLI, GUI, Windows Service and Linux daemon share a single Mining Core. GPU backends manage devices, kernels, buffers and nonce batches, not Stratum connections. CMake supports CUDA, HIP and C++ as native languages, making one build tree for all three feasible.

Qt 6 has mature native Windows/Linux support and provides windeployqt for Windows runtime and plugin deployment. Tauri 2 is a cross-platform alternative, but uses WebView2 on Windows. With a C++/CUDA/HIP core, Rust↔C ABI↔C++/GPU boundaries add maintenance overhead. Rust's official interoperability guidance also recommends a C ABI for Rust/C/C++ boundaries.

[Original Markdown research deliverable](02_ARCHITECTURE_PERFORMANCE.md).

## Architecture design

Maintain the following dependency directions to avoid coupling GUI, networking and kernels:

```text
 CLI ─────────┐
 Qt GUI ──────┼──> Application Controller
 Service ─────┘            │
                           ├── Configuration
                           ├── Monitoring / Local API
                           ├── Stratum Client
                           │       │
                           │       └── Job / Difficulty / Share
                           │
                           └── Mining Scheduler
                                   │
                             HooHash V110 Core
                         ┌─────────┼──────────┐
                         │         │          │
                       CPU       CUDA        HIP
                                    \          \
                                     \        OpenCL fallback
                                      │
                              Candidate Nonces
                                      │
                            CPU Canonical Validator
                                      │
                                 Share Submit
```

For multiple GPUs, use **one worker per GPU + global job generation + a 64-bit nonce allocator**. Increment the generation when a new Stratum job arrives. Even if an old GPU batch finishes, it must not submit if its generation is no longer eligible. This allows stale work, failover and nonce deduplication across cards without requiring GPU backends to understand Stratum. See the ledger for the later distinction between scheduler generation and submission eligibility.

Before sending a GPU candidate nonce to the pool, the canonical CPU implementation should **recompute the complete HooHash**. The cost is incurred only for rare candidates, but can prevent invalid shares caused by GPU compilers, drivers or kernel regressions.

Mixed CPU/GPU mining should be supported, but should not use all CPU cores by default. CPU threads also handle GPU driver submission, Stratum, GUI, telemetry and candidate verification. Decide whether CPU mining is useful by measuring total Hash/Watt and whether GPU throughput declines, not just by adding CPU hashrate to the total.

The Hoominer README already described CPU, CUDA, OpenCL, GPU selection and work multipliers; PEPEPOW's official mining page also listed CPU, NVIDIA and AMD packages. Multiple backends therefore reflect existing practice rather than a purely theoretical design.

## GPU and performance strategy

HooHash V110 is likely to be limited primarily by **FP64 throughput, double-precision transcendental latency, branch divergence and register pressure**, rather than VRAM bandwidth. A 64×64 double matrix is about 32 KiB and can be reused for many nonces within a job, whereas the inner loop may repeatedly execute expensive FP64 nonlinear operations. This is an inference from reference code structure that must be tested with profilers such as Nsight Compute and rocprof.

Consumer NVIDIA GPUs deserve special attention. The CUDA Best Practices throughput table consulted in the research reports **2 FP64 add/mul/FMA results per SM per clock** for compute capabilities 8.6/8.9 and 12.0/12.1, versus 32 for CC 8.0 and 64 for CC 9.0. RTX 4090 is CC 8.9, and RTX 5090 is CC 12.0. FP32 TFLOPS, CUDA core counts and AI TOPS therefore cannot predict HooHash performance.

The official TGP figures for RTX 4090 and RTX 5090 are 450 W and 575 W respectively. Report **Hash/s and Hash/Watt** together; otherwise comparisons may lead to conclusions quite different from real mining efficiency.

For AMD, HIP is recommended as the primary backend and OpenCL as fallback. At the time of research, Windows HIP/ROCm support included RX 9000, RX 7900 and some RDNA2 cards, with differences between runtime-only and full HIP SDK support. The Linux support matrix also does not cover every GPU generation. OpenCL therefore retains compatibility value, but FP64 is optional: check cl_khr_fp64 or the corresponding OpenCL 3.0 feature at startup.

Optimization priorities:

1. Hoist job-invariant work, improve matrix/read-only data placement, and read back candidates only.
2. Optimize nonce batches and launch overhead.
3. Sweep block/workgroup sizes, register usage, spills and occupancy.
4. Profile branch divergence and nonlinear paths.
5. Profile and optimize the BLAKE3 kernel.
6. Consider architecture-specific Ada, Blackwell and RDNA kernels.
7. Consider changes to FP evaluation order only last.

The official BLAKE3 C implementation already includes runtime CPU SIMD dispatch. Reuse a mature implementation for CPU rather than reinventing SIMD hashing; whether GPU BLAKE3 should be rewritten first depends on its measured share of runtime.

Unverified fast math is particularly important to prohibit. NVCC's --use_fast_math changes precision-related settings, and NVCC may contract FMA operations. NVIDIA also notes that the CPU and GPU use different math libraries; double-precision functions such as sin are specified by ULP error, not a promise of identical bits across platforms. AMD similarly describes -ffast-math as enabling aggressive, lossy floating-point optimizations.

Consequently, claims that a kernel change is 5%, 10% or 20% faster remain hypotheses until **golden vectors, CPU/GPU differential tests and real share validation** all pass.

## Benchmarking and quality assurance

Golden vectors should preserve not just the final digest but, where necessary, matrix digest, first BLAKE3 round, timestamp, nonce and source version. This helps locate regressions in hashing, FP nonlinear stages, endianness or target comparison.

The formal correctness gate should be:

```text
PEPEPOW Core / canonical oracle
            ==
       CPU backend
            ==
       CUDA backend
            ==
        HIP backend
            ==
      OpenCL backend
```

Compare the **entire 32-byte digest bit for bit**, not with a floating-point epsilon. Core's Windows x64 FP64 determinism fix illustrates why this gate is necessary.

The golden corpus should cover all 256 values of nonce & 0xff, different timestamps, nonlinear branch boundaries, NaN/Inf recovery paths, endianness and known mainnet block headers.

A Stratum mock server should simulate subscribe, authorize, difficulty, jobs, accepted/rejected shares, extranonce changes, disconnection, TLS errors, malformed JSON, duplicate shares, pool failover and arrival of a new job during a GPU batch. Hoominer already provided TCP and TLS/SSL Stratum options; a new miner should aim for at least that transport capability.

Competitor benchmarks must fix GPU, driver, OS, power limit, thermal state and job replay stream. Record at least:

```text
raw Hash/s
accepted shares
rejected / stale shares
board power
wall power (if available)
Hash/Watt
temperature
clock
GPU reset/error
process memory / VRAM
```

Do not directly compare dashboard hashrates from two different pools or cite only the miner's highest instantaneous reported number.

A release candidate should undergo a **24-hour functional soak** and a **72-hour final soak**. The most important production stability criteria are zero miner-caused invalid hashes/shares, no overlapping multi-GPU nonce ranges, isolation or clean recovery from GPU resets/OOM, no submissions from invalidated generations after disconnect, and no continuing memory growth.

## Build, CI/CD and security

Recommended CMake presets:

```text
windows-msvc-cpu
windows-msvc-cuda
windows-msvc-hip
linux-gcc-cpu
linux-gcc-cuda
linux-clang-hip
linux-opencl
```

CLI, GUI and daemon should link the same libpepepow_miner_core. Qt belongs only in the GUI target; headless miners should not carry Qt dependencies. Native CUDA/HIP language support in CMake can support this layout.

For Windows, provide a signed installer and a portable CLI package. Qt runtimes can be deployed with windeployqt. Use SHA-256 Authenticode signatures and timestamps for Windows release binaries/packages, as Microsoft SignTool recommends. MSIX signing can provide additional package integrity if adopted.

For Linux, provide tarballs, .deb/.rpm packages and a systemd service. An AppImage may be offered separately for the GUI; the daemon and mining core should not depend on a desktop sandbox.

Separate ordinary hosted CI runners from physical GPU self-hosted runners. GitHub Actions supports Windows/Linux build matrices and labels such as self-hosted, linux, x64, gpu for designated GPU runners.

Recommended release pipeline:

```text
source tag
→ deterministic toolchain
→ unit / golden / integration
→ GPU differential tests
→ package
→ SHA256
→ code/package signing
→ SBOM
→ artifact attestation
→ publish
```

GitHub Artifact Attestations use Sigstore for build provenance. Use them to supplement Authenticode and manifest signatures rather than replace binary signing. Dependency Review can prevent addition of known vulnerable dependencies at PR time.

## Risks and implementation priorities

The largest technical risks, in order, are **FP64/libm deterministic behavior, low FP64 throughput of consumer GPUs, transcendental branch divergence, differences in AMD Windows/Linux support, OpenCL driver differences, and GPU toolchain upgrades changing floating-point behavior**. Correctness regressions are the most severe because the miner can appear fast while producing invalid work.

The Hoosat hoohash repository also presented a licensing signal requiring manual confirmation at the time: the repository LICENSE was MIT, but the hoohash.c header still contained GPLv3-or-later wording. Before copying code into a product, clarify that discrepancy. A lower-risk approach is to implement production kernels independently from public algorithm behavior and test vectors. Consult the later research ledger and provenance audit for subsequent licensing findings.

The specified edisontw/pepepow-miner public URL returned 404 during the original research, so the report could not audit its code. The architectural conclusions instead relied on PEPEPOW Core, Hoosat HooHash/Hoominer, PEPEPOW mining information, and primary NVIDIA, AMD, Qt and CMake technical documentation.

Recommended implementation sequence: **correctness-first CPU oracle → single CUDA GPU → golden/cross validation → mock Stratum → CUDA profiling → multi-GPU → 24h soak → HIP → OpenCL fallback → Qt GUI/API/service → signed updater → 72h release gate**. This addresses the most dangerous HooHash V110 correctness risks before investing in GUI and product engineering, avoiding a miner that appears fast but produces results that consensus will reject. The later adopted roadmap controls actual sequencing.

The original report identifies architecture diagrams, repository directory tree, backend interfaces, benchmark matrix, CI/CD, acceptance criteria and risk matrix as its deliverables. See the [original research](02_ARCHITECTURE_PERFORMANCE.md).

## Traceable source entry points

- [PEPEPOW Core](https://github.com/MattF42/PePe-core), [Hoosat HooHash](https://github.com/HoosatNetwork/hoohash), [Hoominer](https://github.com/HoosatNetwork/hoominer), [PEPEPOW mining](https://pepepow.net/mining/).
- [CMake documentation](https://cmake.org/cmake/help/latest/), [Qt Windows deployment](https://doc.qt.io/qt-6/windows-deployment.html), [Tauri documentation](https://v2.tauri.app/), [Rust interoperability](https://doc.rust-lang.org/nomicon/ffi.html).
- [CUDA Best Practices Guide](https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/), [CUDA compiler documentation](https://docs.nvidia.com/cuda/cuda-compiler-driver-nvcc/), [NVIDIA CUDA GPUs](https://developer.nvidia.com/cuda-gpus), [AMD ROCm documentation](https://rocm.docs.amd.com/), [Khronos OpenCL specifications](https://registry.khronos.org/OpenCL/).
- [BLAKE3](https://github.com/BLAKE3-team/BLAKE3), [Microsoft SignTool](https://learn.microsoft.com/en-us/windows/win32/seccrypto/signtool), [GitHub Actions](https://docs.github.com/en/actions), [GitHub artifact attestations](https://docs.github.com/en/actions/security-for-github-actions/using-artifact-attestations).
- [Research ledger](../RESEARCH_LEDGER.md), [adopted architecture](../ARCHITECTURE.md), [roadmap](../ROADMAP.md), [source licensing assessment](../sources/G0_PROVENANCE_LICENSE_ASSESSMENT.md).

These are research entry points, not reconstructed one-to-one citations or refreshed hardware-support claims.
