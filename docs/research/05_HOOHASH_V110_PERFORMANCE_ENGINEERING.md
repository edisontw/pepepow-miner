# PEPEPOW Miner — HooHash V110 Performance Engineering

**Target path:** `docs/research/05_HOOHASH_V110_PERFORMANCE_ENGINEERING.md`  
**Research date:** 2026-11-30 (Asia/Taipei)  
**Scope:** Phase II document 05 only. No production code, acceptance-gate, release-policy, or license-status changes. This scope follows the attached Phase II brief. fileciteturn0file0

**UTF-8 Markdown attachment:** [05_HOOHASH_V110_PERFORMANCE_ENGINEERING.md](sandbox:/mnt/data/05_HOOHASH_V110_PERFORMANCE_ENGINEERING.md)

## Executive summary

### Evidence classification

This report uses the following labels throughout:

- **VERIFIED SOURCE** — directly supported by repository or authoritative vendor/source documentation.
- **VERIFIED EXPERIMENT** — supported by repository-recorded measurements or validation evidence.
- **ENGINEERING INFERENCE** — a reasoned conclusion that still requires direct profiling or experiment.
- **PROPOSED DESIGN** — a recommended implementation or test approach, not current behavior.
- **UNKNOWN / REQUIRES TESTING** — not established by presently available evidence.

### Examined baselines

The immediately preceding Phase II document 04 examined miner `main` at `3f0b6b1a3f141328694b0fad19ce9cfcb921130d`. That commit remains directly accessible, and the current public repository still describes PEPEPOW Miner as a native CPU/GPU HooHash V110 miner with experimental NVIDIA CUDA support. The GitHub web surface used in this run, however, did not expose a stronger immutable proof that `3f0b6b1...` remained the branch-tip SHA at every instant of this research run. It is therefore treated here as the **examined main baseline**, not as a claim about any later push. citeturn163555view0turn848921view0

PR #61 remains a draft reliability/diagnostics PR, and its examined HEAD is `5ec451290fb8f48c896108a39a879acc47201d74`. The PR explicitly states that it preserves CUDA candidate CPU digest rechecks and does not include a consensus algorithm or kernel rewrite. citeturn848921view1turn163555view1

The Core baseline carried forward from document 04 is `bc08108ceccd957c79040dc7fedc1d56d8d47f97`; that commit is directly verifiable in the PEPEPOW Core repository. The OpenLibm baseline carried forward is `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`, likewise directly verifiable upstream. citeturn163555view2turn163555view3

### Primary conclusions

**VERIFIED SOURCE.** PEPEPOW transitioned to HooHash V110 at mainnet height 4,354,200. The project's research ledger records the consensus-relevant 80-byte header, little-endian nonce at offsets 76–79, Core `hoohashv110` behavior, conditional OpenLibm use, and full-digest validation requirements. The existing architecture research identifies a 64×64 `double` matrix, BLAKE3 stages, and nonlinear FP64 operations as central HooHash characteristics. citeturn756673search2turn217819view3turn217819view4

**VERIFIED SOURCE.** The current miner design keeps GPU candidates behind a mandatory full 32-byte CPU digest recheck. PR #61 explicitly says this invariant is preserved. No optimization in this report weakens or removes that safeguard. citeturn848921view1

**VERIFIED SOURCE.** NVIDIA's current CUDA Programming Guide lists compute capability 8.6 with a **64:1 FP32:FP64 non-Tensor throughput ratio**, up to 48 resident warps per SM, 1,536 resident threads per SM, 64K 32-bit registers per SM, and no FP64 Tensor Core support for CC 8.6. Those facts make FP64 issue throughput, dependency latency, register pressure, occupancy, and divergence credible profiling targets for an RTX 3060; they do not establish which one currently dominates HooHash. citeturn756673search4

**ENGINEERING INFERENCE.** The highest-value first optimization work is measurement rather than arithmetic rewriting: verify job-invariant matrix reuse, quantify per-stage kernel time, inspect register spills and achieved occupancy, sweep block and batch geometry, measure nonlinear branch distribution, separate BLAKE3 time from matrix/nonlinear time, and compare cold versus warm CUDA execution.

**VERIFIED SOURCE.** `nvcc` enables multiply-add contraction by default through `--fmad=true`. NVIDIA documents that FMA performs one rounding whereas separate multiplication and addition perform two, so fused and unfused execution can yield different bits. NVIDIA also documents that `--use_fast_math` changes precision-related compiler behavior and substitutes selected math intrinsics. Those transformations are consensus-sensitive when their results feed a proof-of-work digest. citeturn536431search0turn536431search1turn536431search2

**PROPOSED DESIGN.** HooHash performance work should proceed as a gated ladder: establish a reproducible benchmark manifest; collect CPU/CUDA stage profiles; implement only semantics-preserving structural changes; rerun complete 32-byte differential parity after each change; and then perform physical RTX 3060 A/B testing with power, clocks, thermals, active/whole throughput, stop/job-transition latency, stale counts, and resource stability. Persistent CUDA execution should be one controlled A/B variable, not an assumed optimization.

## Current implementation and algorithm audit

### HooHash V110 dataflow

The project's verification ledger records that PEPEPOW Core hashes an 80-byte header and that the nonce occupies bytes 76–79 in little-endian order. The same ledger records that `hoohashv110` performs a final reversal, conditionally selects OpenLibm, and has explicit invalid-length behavior. These details are consensus behavior; changing serialization, nonce ordering, final digest ordering, or special-case semantics is not an optimization. citeturn217819view3

At a useful engineering level, the examined algorithm lineage is:

```text
header fields
  -> canonical 80-byte serialized header
  -> nonce injection at bytes 76..79 (little-endian)
  -> BLAKE3-derived state / seed material
  -> job-invariant 64x64 FP64 matrix generation
  -> per-nonce state/vector preparation
  -> 64x64 FP64 traversal / accumulation
  -> state-dependent nonlinear FP64 transformation
  -> conversion / folding stages
  -> final BLAKE3
  -> 32-byte HooHash V110 digest
  -> target comparison
```

The existing project architecture research describes HooHash as using a 64×64 `double` matrix, a 64-element nibble/state vector, BLAKE3, and FP64 nonlinear functions including operations such as `sin`, `cos`, `exp`, `sqrt`, and `floor` selected from accumulated state. It explicitly notes that this is not an ordinary GEMM problem. citeturn217819view4

A 64×64 binary64 matrix contains 4,096 doubles and occupies 32 KiB. This is small relative to RTX 3060 VRAM but large enough that placement among global/read-only/constant/shared paths can materially alter cache/resource behavior; placement therefore needs profiling rather than assumption. NVIDIA documents 64 KiB of constant memory but a smaller per-SM constant-cache working set for CC 8.6. citeturn756673search4

### Job-invariant versus nonce-dependent work

**VERIFIED SOURCE / carried from document 04.** The current CUDA path is a child-process execution model around bounded searches, while the helper internally executes multiple GPU batches. The previously examined helper receives job/header-derived data including the matrix and returns candidate data, after which the parent performs the mandatory full-digest CPU recheck. This distinction matters because process/request lifetime and internal GPU batch lifetime are not equivalent.

**ENGINEERING INFERENCE.** Matrix generation appears structurally suited to job-level reuse if its seed depends only on nonce-independent header/job state. That property must be confirmed from the exact pinned Core/miner symbols before changing production code. If confirmed, matrix construction and H2D transfer should happen at most once per immutable job identity per CUDA-engine lifetime rather than once per nonce or inner batch.

| Stage | Expected invariance | Performance question | Correctness requirement |
|---|---|---|---|
| Header serialization | Job + nonce | Can the fixed prefix be prepared once? | Exact Core byte layout |
| Nonce insertion | Per nonce | Can it be generated cheaply on device? | Exact LE encoding, no wrap |
| Initial BLAKE3 | Often per nonce | What fraction of total time? | Bit-identical output |
| Matrix seed | Likely job-level | Confirm dependency graph | Exact Core seed |
| Matrix generation | Likely job-level | Cache/reuse across batches? | Full matrix parity |
| Matrix traversal | Per nonce | FP64 hotspot candidate | Preserve operation order |
| Nonlinear transform | Per nonce | Branch/latency/divergence | Same branch/math semantics |
| Final BLAKE3 | Per nonce | Separate tuning target | Bit-identical output |
| Target compare | Per nonce/candidate | Keep device-side if exact | Correct 256-bit semantics |
| Parent CPU recheck | Candidate-only | Never remove | Full 32-byte parity |

### CPU path

The official BLAKE3 C implementation supports dynamic x86 dispatch and selects among portable C, SSE2, SSE4.1, AVX2, and AVX-512 implementations according to CPU capabilities. That makes it unnecessary to assume a scalar BLAKE3 bottleneck before verifying which backend the actual PEPEPOW build selects. citeturn536431search3turn536431search5

**ENGINEERING INFERENCE.** On the Ryzen 5 7600X, CPU HooHash performance may be a mixture of BLAKE3 throughput, scalar or partially vectorized FP64 nonlinear work, cache behavior, synchronization, and nonce scheduling. Established BLAKE3 dispatch is a much lower-risk SIMD target than manually vectorizing the consensus-sensitive nonlinear FP64 path.

### CUDA path

NVIDIA's CC 8.6 limits establish the hardware envelope but not the application bottleneck. The architecture allows 48 resident warps and 1,536 threads per SM, but achieved occupancy depends on block geometry, registers, shared memory, and other resources. The 64:1 FP32:FP64 throughput ratio is especially relevant to a binary64-heavy workload. citeturn756673search4

**ENGINEERING INFERENCE.** HooHash can plausibly operate in several limiting regimes:

1. **FP64 issue or dependency limited** — arithmetic pipelines or serial FP64 dependencies dominate.
2. **Nonlinear-function limited** — state-dependent transcendental operations dominate.
3. **Register/occupancy limited** — large per-thread live state lowers residency or causes spills.
4. **Control-flow limited** — warp divergence serializes different nonlinear paths.

These are not mutually exclusive, and only profiling can distinguish them.

## Performance engineering analysis

### NVIDIA RTX 3060 / SM 8.6

#### FP64 throughput

**VERIFIED SOURCE.** NVIDIA lists the non-Tensor FP32:FP64 throughput ratio for CC 8.6 as 64:1. This is a hardware characteristic rather than a miner implementation defect. citeturn756673search4

If Nsight Compute shows high FP64 utilization, low memory pressure, and dependency-related warp stalls, memory-layout changes may offer little. If FP64 utilization is low while occupancy, branch divergence, or spill traffic is poor, implementation-level headroom is more likely. This is an **ENGINEERING INFERENCE** to be tested.

Required observations include:

```text
SM throughput / relevant FP64 utilization
eligible warps per cycle
issued warps per cycle
warp stall reasons
achieved occupancy
registers per thread
local-memory traffic
branch/divergence behavior
L1/L2/global memory behavior
kernel duration distribution
```

Nsight Compute supports section-based and metric-based collection and provides an occupancy query facility; exact metric names should be queried on the installed tool version rather than hard-coded from another release. citeturn756673search5turn756673search6

#### Register pressure and spills

NVIDIA documents 64K 32-bit registers per SM and a maximum of 255 32-bit registers per thread for CC 8.6. Binary64 state therefore consumes register capacity quickly relative to an FP32-heavy kernel. citeturn756673search4

**ENGINEERING INFERENCE.** A 64-element working vector plus accumulators and nonlinear-function temporaries can generate substantial live state. If the compiler spills, those values move through the local-memory/cache hierarchy and can significantly change performance.

The safe optimization sequence is:

```text
measure ptxas register count
        ↓
measure spill loads/stores and local traffic
        ↓
inspect achieved occupancy and stall reasons
        ↓
change live ranges / code structure
        ↓
rerun full digest parity
        ↓
remeasure
```

Arbitrarily lowering `--maxrregcount` is not recommended as a first step because higher nominal occupancy can be offset by increased spilling.

#### Occupancy

Maximum theoretical occupancy is not itself a performance target. The target is enough resident work to hide the actual latency of this kernel without creating excess spills or other resource pressure.

**PROPOSED DESIGN.** Sweep legal block sizes such as:

```text
64
96
128
160
192
256 threads/block
```

For every point record:

```text
registers/thread
shared memory/block
active blocks/SM
achieved occupancy
kernel time/hash
FP64 utilization
warp stall profile
branch metrics
spill traffic
```

Choose the fastest parity-preserving configuration, not the configuration with the largest occupancy percentage.

#### Branch divergence and nonlinear functions

The current research record identifies state-dependent nonlinear operations in HooHash, so different threads can plausibly choose different paths. A warp that executes several distinct nonlinear branches can lose parallel efficiency even before transcendental latency itself is considered. citeturn217819view4

**PROPOSED DESIGN.** Use profiling-only branch counters or a deterministic corpus to characterize path frequency by job and nonce range.

Lower-risk experiments include:

```text
remove redundant condition recomputation
hoist branch-invariant constants
shorten unrelated temporary live ranges
improve read-only matrix access
preserve exact arithmetic order within each branch
```

High-risk experiments include:

```text
arithmetic reassociation
approximate transcendental replacements
forced predication that changes executed arithmetic
FMA introduction/removal without parity proof
```

#### Matrix placement

NVIDIA documents 64 KiB of constant memory, but the effective constant-cache working set per SM is smaller. Constant memory performs best when warp lanes access common addresses; divergent addresses can serialize accesses. citeturn756673search4

**ENGINEERING INFERENCE.** If HooHash matrix traversal is data-dependent, constant memory is not automatically superior. Benchmark candidates should include:

```text
ordinary global/read-only cached access
compiler read-only cache path
constant memory if access coherence is favorable
partial shared-memory tiling only if block-level reuse is demonstrated
```

Copying the entire 32 KiB matrix to shared memory for every block would consume a substantial fraction of the CC 8.6 shared-memory budget and add copy/synchronization cost, so it should not be adopted without evidence. citeturn756673search4

#### Block, grid, and nonce batch size

Batch size trades throughput against responsiveness:

```text
larger batch
  -> lower relative launch/IPC/setup cost
  -> potentially higher active H/s
  -> longer cancellation boundary
  -> potentially more stale work after job changes
```

**PROPOSED DESIGN.** Test geometric nonce batch sizes rather than tiny linear increments:

```text
2^12
2^13
2^14
2^15
2^16
2^17
```

If one outer CUDA request includes multiple internal kernel batches, record both dimensions separately.

The selected configuration should optimize whole mining behavior, not merely active H/s. A setting that improves kernel throughput but worsens stale work or stop latency may be inferior overall.

#### Context initialization and persistence

The current project state and document 04 distinguish the per-bounded-search child process from the multiple GPU batches executed within that child. There is not yet evidence that process/context startup was the dominant cause of the historical live-pool throughput gap.

**PROPOSED DESIGN.** Compare one-shot and persistent engines using identical replay jobs and nonce ranges, separately timing:

```text
process spawn
CUDA runtime/context initialization
module load/JIT, if any
allocation/setup
matrix H2D
kernel launches
kernel execution
candidate D2H
helper-side verification/oracle work
parent CPU recheck
shutdown
```

Cold first-run results and warm steady-state results must be reported independently.

#### Host/device transfer

A 32 KiB per-job matrix is small relative to VRAM capacity, but transfer overhead can still matter if repeated too frequently or if inner batches are very short.

Pinned memory and asynchronous copies should only be introduced after demonstrating useful overlap. NVIDIA's CUDA model requires page-locked host memory for the standard genuinely asynchronous host/device copy path, and overlap benefits still depend on stream scheduling and hardware capability. citeturn536431search1

### CPU performance

#### BLAKE3 dispatch

The official BLAKE3 C implementation detects x86 CPU features at runtime and can use SSE2, SSE4.1, AVX2, or AVX-512. citeturn536431search3turn536431search5

**PROPOSED DESIGN.** Record the selected BLAKE3 backend in benchmark evidence and compare:

```text
current/default dispatch
portable-only diagnostic build
architecture-enabled release build
```

This helps determine whether BLAKE3 or FP64 transformation dominates CPU time.

#### Threading and nonce partitioning

The research ledger already treats wire nonce width and nonce-wrap avoidance as an architectural correctness concern. citeturn217819view3

**PROPOSED DESIGN.** Give each CPU worker a non-overlapping contiguous nonce range and an immutable job snapshot. Workers should observe cancellation/generation changes without taking a global inner-loop lock.

For the 6-core/12-thread Ryzen 7600X, benchmark:

```text
1
2
4
6
8
10
12 CPU workers
```

Do not assume SMT improves HooHash until measured.

#### Cache locality

The 32 KiB matrix is small enough to fit within ordinary CPU cache hierarchies, but whether one immutable shared matrix or per-thread copies are faster is implementation dependent.

**PROPOSED DESIGN.** Start with one immutable shared matrix and thread-local nonce state. Measure before duplicating matrix data.

#### Affinity

Affinity may improve repeatability or reduce migration, but it can also compete with GUI, networking, CUDA driver threads, and candidate verification.

**PROPOSED DESIGN.** Keep affinity an experiment rather than a default. Compare:

```text
OS default scheduling
physical-core-first pinning
SMT-inclusive pinning
```

#### Mixed CPU/GPU operation

The existing architecture research already warns that mixed CPU/GPU mining should be evaluated using total efficiency and GPU interference, rather than simply summing nominal CPU and GPU H/s. citeturn217819view4

A controlled experiment should compare:

```text
GPU only
GPU + 1 CPU worker
GPU + 2 CPU workers
GPU + 4 CPU workers
GPU + 6 CPU workers
GPU + 12 CPU workers
CPU-only equivalents
```

Record:

```text
CPU active H/s
GPU active H/s
combined whole-session H/s
difficulty-weighted accepted work where applicable
CPU package power
GPU board power
wall power if available
GPU kernel latency
job-transition latency
stop latency
GUI/network responsiveness
```

### Correctness-preserving optimization classification

| Optimization | Classification | Rationale |
|---|---|---|
| Cache confirmed job-invariant matrix | Safe to investigate | No arithmetic change if identity/lifetime are exact |
| Reuse CUDA allocations/context | Safe to investigate | Lifecycle change rather than hash math |
| Sweep block/grid/batch sizes | Safe to investigate | Scheduling geometry only |
| Shorten temporary live ranges | Safe to investigate | May reduce registers without arithmetic change |
| Remove redundant identical loads | Safe to investigate | Requires generated-code confirmation |
| Use upstream BLAKE3 runtime dispatch | Safe to investigate | Established implementation, still parity-test |
| CPU thread-count tuning | Safe to investigate | Scheduling only |
| CPU affinity | Safe to investigate | Scheduling only |
| Matrix address-space placement | Requires full differential validation | Intended semantics-neutral, but codegen changes |
| Persistent CUDA helper | Requires full differential validation | Cache/lifetime/generation risk |
| Manual SIMD of nonlinear FP64 | High consensus risk | Evaluation order may change |
| FMA policy change | High consensus risk | Changes rounding points |
| Reassociation | High consensus risk | May change binary64 result |
| `-ffast-math` / `--use_fast_math` | Not recommended | Explicitly relaxes FP behavior |
| Approximate transcendental intrinsics | Not recommended | Consensus output may change |
| Custom polynomial libm replacement | Not recommended | Consensus output may change |
| FP32/TF32/Tensor Core rewrite | Not recommended | Changes algorithm arithmetic |
| Remove parent CPU full-digest recheck | Not recommended | Violates adopted invariant |

## Floating-point determinism and consensus risk

### FMA contraction

NVIDIA documents `--fmad=true` as the NVCC default and defines it as contraction of multiply and add/subtract into FMAD, FFMA, or DFMA. NVIDIA's IEEE-754 material explains that an FMA has one rounding while separate multiply and add have two, so results can differ at the bit level. citeturn536431search0turn536431search2

Therefore:

```cpp
double z = a * b + c;
```

does not, by source spelling alone, guarantee identical fused/unfused execution across toolchains.

**PROPOSED DESIGN.** Record the compiler version and effective FP flags for every consensus-sensitive host and CUDA translation unit. Where Core behavior depends on fused or unfused execution, make that property explicit and validate it with intermediate and final vectors rather than relying on toolchain defaults.

### Fast math

NVIDIA documents that `--use_fast_math` implies settings including `--fmad=true`, `--ftz=true`, reduced-precision single-precision division/square root, and substitution of selected functions by fast intrinsics. citeturn536431search0turn536431search1

Even if the main HooHash path is binary64, enabling broad fast-math is inappropriate for consensus code because it reduces the explicitness and stability of the arithmetic contract.

**Recommendation:** do not compile consensus HooHash code with global fast-math settings.

### Reassociation and evaluation order

The following expressions are mathematically related but need not be bit-identical under IEEE-754 execution:

```text
(a + b) + c    versus    a + (b + c)
a*b + c        versus    fma(a,b,c)
x / y          versus    x * reciprocal(y)
serial reduction versus reordered/vector reduction
```

NVIDIA's FMA documentation directly demonstrates the difference in rounding behavior between fused and separate operations. citeturn536431search2

Any transformation of this kind should be treated as **HIGH CONSENSUS RISK** unless the exact Core contract and complete digest differential testing prove equivalence.

### Transcendental functions and cross-platform libm

OpenLibm describes itself as a portable standalone `libm` intended to work consistently across compilers and operating systems. citeturn536431search4

The PEPEPOW project research trail records OpenLibm and strict FP behavior as important to cross-platform HooHash consistency. citeturn217819view4turn217819view3

CUDA device math is a separate implementation. NVIDIA specifies error characteristics/ULP bounds for device math rather than promising bit identity with a specific host libm. citeturn536431search1

Therefore a CUDA `sin`, `cos`, `exp`, or related call cannot be assumed to match OpenLibm bit-for-bit simply because both use `double`.

**PROPOSED DESIGN.** Preserve two independent correctness layers:

```text
large offline GPU-vs-canonical-CPU full-digest differential corpus
+
mandatory parent CPU full 32-byte recheck of every candidate
```

If a CUDA translation cannot reproduce the canonical digest, it cannot safely serve as a consensus candidate generator.

### Rounding and conversion

Document 04 identified explicit round-toward-zero conversion behavior in the examined CUDA translation. Conversion mode, signedness, narrowing, `floor`, NaN/Inf handling, and boundary behavior can influence later branch selection and therefore final hashes.

**PROPOSED DESIGN.** Add intermediate-vector tests immediately around:

```text
integer boundaries
branch thresholds
nonlinear-function special values
conversion boundaries
NaN/Inf recovery paths
```

Final digest parity remains the authoritative pass/fail condition.

## Reproducible profiling and benchmark framework

### Benchmark manifest

Every result should capture at least:

```yaml
research_date: 2026-11-30
miner_sha: <exact commit>
pr_sha: <if applicable>
core_sha: bc08108ceccd957c79040dc7fedc1d56d8d47f97
openlibm_sha: 9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d

os: Windows 11 / WSL Ubuntu 24.04
cpu: AMD Ryzen 5 7600X
ram: 32 GiB DDR5
gpu: NVIDIA GeForce RTX 3060 12GB
compute_capability: 8.6

driver: <exact>
cuda_toolkit: <exact>
nvcc: <exact>
compiler: <exact>
cmake: <exact>
build_type: Release
compiler_flags: [...]

gpu_power_limit_w: <exact>
gpu_clock_observed: <min/avg/max>
gpu_memory_clock_observed: <min/avg/max>
gpu_temperature_c: <min/avg/max>

cpu_threads: <n>
cuda_block_size: <n>
cuda_inner_batch: <n>
outer_nonce_request: <n>
persistent_engine: true/false

job_fixture_sha256: <digest>
target_fixture: <value>
duration_s: <value>
warmup_s: <value>
```

### Measurement definitions

**Active search H/s**

```text
hashes searched / active-search time
```

Setup, waiting, reconnect, and teardown time should be excluded only when the active interval is explicitly defined.

**Whole-session H/s**

```text
total searched hashes
/
wall-clock time from mining-session start through completed stop
```

**Difficulty-weighted accepted work rate**

Use the PEPEPOW-specific target/difficulty relationship verified from the miner/pool implementation. Do not assume Bitcoin-style `difficulty × 2^32` semantics without source confirmation. This requirement is explicitly part of the Phase II brief. fileciteturn0file0

**Hash/Watt**

Report at least:

```text
active H/s / average GPU board power
whole-session H/s / average GPU board power
```

For mixed CPU/GPU operation, whole-system wall power is preferable if available; otherwise CPU package and GPU board power should be reported separately.

**Kernel latency**

Report:

```text
minimum
median
p90
p95
p99
maximum
launch count
```

**Job transition latency**

```text
job received
  -> old generation cancellation observed
  -> first launch for new generation
```

**Stop latency**

```text
stop request
  -> mining ceased
  -> child/helper resources reaped
```

**Stale candidate ratio**

```text
locally verified candidates classified stale before submission
/
all locally verified candidates
```

This should remain distinct from pool rejection rate.

### Sample sizes and experimental controls

For microbenchmarks:

```text
>=10 warmup iterations
>=30 measured repetitions/configuration
identical deterministic jobs
identical nonce ranges
one variable changed per experiment
randomized configuration order where practical
continuous clock/temperature telemetry
```

For steady-state GPU throughput:

```text
>=5 independent 60-second runs per configuration
after thermal stabilization
+
>=1 run of at least 15 minutes for finalists
```

For correctness:

```text
all existing golden vectors
existing 10,000-case corpus if still current
branch-focused cases
nonce-byte coverage
boundary/conversion corpus
deterministic random corpus with saved seed
full 32-byte digest comparison
mandatory CPU recheck for every physical GPU candidate
```

The repository currently describes G0 as having full 32-byte parity and a 10,000-case corpus, so that corpus should remain part of the regression floor unless superseded by stronger evidence. citeturn848921view0

### Statistical reporting

A performance claim should report:

```text
median
mean
standard deviation
p95
95% confidence interval or bootstrap interval where practical
```

Do not claim improvement from one run.

**PROPOSED initial decision thresholds**, to be calibrated against actual variance:

```text
micro-kernel:
  >=3% median improvement
  confidence interval excludes zero

active H/s:
  >=3% median improvement over >=5 runs

whole-session H/s:
  >=3% median improvement
  no correctness or responsiveness regression

stop latency p95:
  <=10% relative regression
  and within product target

job-transition latency p95:
  <=10% relative regression
  and within product target
```

These are research recommendations, not existing project acceptance gates.

### Nsight Systems

Subject to the installed version supporting these options:

```bash
nsys profile \
  --trace=cuda,nvtx,osrt \
  --sample=cpu \
  --stats=true \
  --force-overwrite=true \
  -o hoohash_cuda_timeline \
  <miner-or-cuda-helper> <deterministic-offline-args>
```

Use the timeline to identify:

```text
process startup
CUDA runtime/context initialization
allocation
H2D matrix transfer
launch gaps
kernel execution
synchronization
candidate D2H
CPU/helper verification
shutdown
```

### Nsight Compute

NVIDIA recommends querying available sets, sections, and metrics because the available metric surface depends on tool/device version. citeturn756673search5

Start with:

```bash
ncu --list-sets
ncu --list-sections
ncu --query-metrics
```

Then, if supported:

```bash
ncu \
  --set full \
  --kernel-name regex:.*hoo.* \
  --launch-count 10 \
  -o hoohash_kernel \
  <cuda-helper> <deterministic-offline-args>
```

If full replay is too intrusive:

```bash
ncu \
  --section SpeedOfLight \
  --section Occupancy \
  --section LaunchStats \
  --section WarpStateStats \
  --section MemoryWorkloadAnalysis \
  --kernel-name regex:.*hoo.* \
  -o hoohash_targeted \
  <cuda-helper> <deterministic-offline-args>
```

Modern Nsight Compute versions expose explicit register-spill-related metrics; the installed tool should be queried for the exact metric name. citeturn756673search6

### Compiler resource report

For a profiling-only CUDA build:

```bash
nvcc ... -Xptxas=-v
```

Capture:

```text
registers/thread
stack frame
spill stores
spill loads
constant-memory use
```

### NVIDIA telemetry

A practical telemetry capture is:

```bash
nvidia-smi \
  --query-gpu=timestamp,name,driver_version,pstate,clocks.sm,clocks.mem,temperature.gpu,power.draw,power.limit,utilization.gpu,utilization.memory,memory.used \
  --format=csv \
  -l 1
```

Power-limit or clock locking should be an explicit Owner-controlled research condition, not normal miner behavior.

### CPU profiling

Windows candidates:

```text
Windows Performance Recorder / Analyzer
Visual Studio Profiler
AMD uProf, if supported
```

Linux/WSL candidates:

```bash
perf stat -d -- <cpu-offline-benchmark>
perf record -g -- <cpu-offline-benchmark>
perf report
```

If WSL does not expose required hardware counters, record that as a limitation rather than substituting inferred values.

### Controlled one-variable experiments

Run these independently:

```text
block-size sweep
inner GPU batch sweep
outer request-size sweep
matrix placement
one-shot vs persistent engine
allocation reuse
CPU thread count
CPU affinity
mixed CPU/GPU worker count
```

Do not combine several unmeasured changes in the first experiment because causal attribution would be lost.

### Historical versus local measurements

The Phase II brief requires these evidence sets to remain separate: historical CPU POOL `992 accepted / 8 rejected`; four historical bounded CPU/CUDA POOL/SOLO sessions `37 accepted / 0 rejected` with `22/22` CUDA CPU rechecks; historical continuous RTX 3060 POOL `258 accepted / 6 rejected`, `46` stale candidates, `55,552` hashes over `792.952061 s`, with `863.809201 H/s` active, `70.057199 H/s` whole-session, and `31.984824 H/s` difficulty-weighted accepted work. fileciteturn0file0

The brief separately records later localhost results of roughly `39.9 kH/s` active / `32.2 kH/s` whole-session for Windows CPU, `5.0 kH/s` active / `1.9 kH/s` whole-session for Windows RTX 3060, and `37,281.7 H/s` active / `37,034.9 H/s` whole-session for the 600-second WSL CPU soak. These runs used different conditions and must not be interpreted as causal improvements over the live-pool evidence. fileciteturn0file0

PR #61 independently confirms the WSL 10-minute result: 22,230,948 hashes at `37,281.7 H/s` active and `37,034.9 H/s` whole-session, with zero accepted/rejected/stale/error events, and explicitly states that no live pool was contacted during that PR. citeturn848921view1

The same PR explicitly states that its local loopback profiles do not explain or replace the historical continuous-pool rejection evidence. citeturn848921view1

## Validation, acceptance, rollback, and backlog

### Test matrix

| Area | Test | Platform | Required result |
|---|---|---|---|
| Core parity | Known vectors | Windows/Linux CPU | Full 32-byte match |
| Core parity | 10k corpus | Windows/Linux CPU | Full 32-byte match |
| CUDA parity | Same corpus | RTX 3060 | Full 32-byte match |
| CUDA parity | Branch-focused corpus | RTX 3060 | Full 32-byte match |
| CUDA parity | Boundary/conversion corpus | RTX 3060 | Full 32-byte match |
| Candidate recheck | Forced-candidate fixtures | RTX 3060 + CPU | Every candidate rechecked |
| Block sweep | Legal sizes 64–256 | RTX 3060 | Profile + zero parity failures |
| Batch sweep | Geometric nonce batches | RTX 3060 | Throughput/latency curve |
| Cold/warm | First vs steady run | RTX 3060 | Separate distributions |
| Persistence | One-shot vs persistent | RTX 3060 | A/B evidence |
| Stability | ≥15 min finalist | RTX 3060 | No monotonic VRAM/RSS leak |
| CPU threads | 1–12 | Ryzen 7600X | Scaling/power curve |
| Mixed mode | CPU sweep + GPU | Owner system | No overlap; quantify interference |
| Stop | Repeated cooperative stop | Windows/Linux | Bounded latency |
| Job update | Rapid deterministic replay | CPU/CUDA | Correct generation fencing |
| Toolchain | CUDA/compiler change | Supported targets | Full parity rerun |

### Acceptance criteria for an optimization PR

An optimization should advance only if:

- full 32-byte digest parity passes all mandatory corpora;
- every GPU candidate still receives parent CPU full-digest verification;
- nonce overlap and wrap remain impossible;
- no undocumented fast-math, relaxed-FP, approximate transcendental, or contraction behavior enters consensus code;
- the benchmark manifest is complete;
- performance is measured against an unchanged baseline on the same hardware and replay workload;
- both active and whole-session throughput are reported;
- stop/job-transition latency is not materially degraded;
- stale behavior is measured rather than hidden by active-search metrics;
- power, utilization, clocks, temperature, and VRAM are recorded;
- no monotonic resource leak appears in finalist soak testing;
- compiler/toolchain flag changes trigger full parity reruns;
- historical live-pool evidence remains unchanged and separately labeled.

### Rollback strategy

Each performance change should be independently reversible:

```text
baseline
  -> one optimization
  -> full parity
  -> microprofile
  -> system benchmark
  -> accept or revert
```

Keep the previous known-good CUDA path until a replacement has complete parity, reproducible performance data, cancellation/job-transition evidence, and resource-stability evidence.

Persistent execution should retain the one-shot engine as an experimental fallback, consistent with the Phase II architecture requirement. fileciteturn0file0

### Prioritized backlog

#### P0 — evidence before optimization

| Item | Expected impact | Cost | Consensus risk | Required evidence |
|---|---|---:|---:|---|
| Freeze exact benchmark manifest | Enables all later decisions | Low | Low | Reproducible record |
| Add stage-level CUDA timing/NVTX | High diagnostic value | Low–Med | Low | Nsight timeline |
| Capture `ptxas` registers/spills | High diagnostic value | Low | Low | Compiler output |
| RTX 3060 Nsight Compute baseline | High | Medium | Low | Kernel report |
| Verify matrix invariance from pinned source | Potentially high | Low | Low | Dataflow audit |
| Separate cold/warm CUDA timings | Medium | Low | Low | Repeated runs |
| Confirm CPU BLAKE3 dispatch | Medium | Low | Low | Runtime/build evidence |

#### P1 — low-risk structural experiments

| Item | Expected impact | Cost | Consensus risk | Required evidence |
|---|---|---:|---:|---|
| Block-size sweep | Medium | Low | Low | A/B profile |
| Inner/outer batch sweep | Medium–High | Low | Low | Throughput + latency |
| Reuse confirmed job matrix | Medium–High | Medium | Low | Parity + A/B |
| Reuse allocations/context | Medium | Medium | Low–Med | Cold/warm A/B |
| Shorten register live ranges | Medium | Medium | Low | SASS/resources + parity |
| Remove avoidable H2D recopy | Low–Med | Medium | Low | Timeline |
| CPU thread-count tuning | Medium | Low | Low | Scaling curve |

#### P2 — architecture-aware experiments

| Item | Expected impact | Cost | Consensus risk | Required evidence |
|---|---|---:|---:|---|
| Matrix placement variants | Unknown–Medium | Medium | Low–Med | Cache/memory profile |
| Persistent subprocess | Unknown–Medium | High | Medium | Lifecycle + A/B |
| CPU/GPU mixed scheduling | Medium | Medium | Low | Total-efficiency study |
| Divergence-oriented code layout | Unknown–Medium | High | Medium | Branch profile + parity |
| GPU BLAKE3 tuning | Unknown | High | Medium | Stage timing first |

#### P3 — only after bottleneck proof

| Item | Expected impact | Cost | Consensus risk | Disposition |
|---|---|---:|---:|---|
| Manual FP64 SIMD restructuring | Unknown | High | High | Defer |
| Deliberate FMA policy change | Unknown | Medium | High | Defer unless oracle requires |
| Custom transcendental implementation | Unknown | Very High | Very High | Do not pursue casually |
| `--use_fast_math` | Unknown | Low | Very High | Do not use |
| Reduced precision / Tensor Core path | Potential raw speed | High | Semantics-breaking | Not compatible |
| Remove CPU recheck | Tiny candidate-only saving | Low | Unacceptable | Do not do |

### Open questions

1. **UNKNOWN / REQUIRES TESTING.** Which exact miner source files and symbols currently implement the CUDA matrix traversal and nonlinear transformation at the examined main baseline and PR #61 HEAD? The GitHub web index in this research run did not reliably expose every source blob, so repository-local `git grep` should freeze those symbols before implementation.
2. **UNKNOWN / REQUIRES TESTING.** Is matrix generation provably nonce-independent in the exact pinned Core path, including seed masking and every header dependency?
3. **UNKNOWN / REQUIRES TESTING.** What are the RTX 3060 kernel's registers/thread, spill loads/stores, achieved occupancy, eligible warps/cycle, and principal stall reasons?
4. **UNKNOWN / REQUIRES TESTING.** What percentage of CUDA execution time is BLAKE3, matrix traversal, nonlinear transformation, and candidate handling?
5. **UNKNOWN / REQUIRES TESTING.** What is the real nonlinear branch distribution across representative PEPEPOW job fixtures?
6. **UNKNOWN / REQUIRES TESTING.** Does the current CUDA translation use native CUDA transcendental functions, a deterministic port, or another mechanism for matching the canonical CPU digest?
7. **UNKNOWN / REQUIRES TESTING.** Which exact NVCC floating-point flags are active in the Release build, especially FMA contraction and architecture flags?
8. **UNKNOWN / REQUIRES TESTING.** Is every consensus-sensitive host nonlinear call routed through the intended OpenLibm implementation on Windows and Linux?
9. **UNKNOWN / REQUIRES TESTING.** Which BLAKE3 runtime backend is selected on the Ryzen 7600X build?
10. **UNKNOWN / REQUIRES TESTING.** How much of the historical whole-session gap came from process/context startup, job transitions, pool waiting, batch granularity, or unrelated conditions? Current evidence does not establish causality.
11. **UNKNOWN / REQUIRES TESTING.** Which GPU batch size maximizes accepted useful work under rapid job changes rather than merely maximizing active H/s?
12. **UNKNOWN / REQUIRES TESTING.** What CPU thread count maximizes total system efficiency while the RTX 3060 is active?
13. **UNKNOWN / REQUIRES TESTING.** How stable are tuned block/batch settings across CUDA toolkit and driver changes?
14. **PROPOSED DESIGN.** Should tuning be a static per-architecture table or a short deterministic startup autotune?
15. **PROPOSED DESIGN.** Persistent matrix reuse should require an explicit immutable matrix/job identity so that same-ID replacement jobs cannot accidentally reuse stale state.

### References

Primary project sources include the current PEPEPOW Miner repository, examined main commit `3f0b6b1a3f141328694b0fad19ce9cfcb921130d`, PR #61 and its examined HEAD `5ec451290fb8f48c896108a39a879acc47201d74`, the research ledger, and the existing architecture/performance report. citeturn848921view0turn163555view0turn848921view1turn163555view1turn217819view3turn217819view4

PEPEPOW Core was examined at `bc08108ceccd957c79040dc7fedc1d56d8d47f97`; the Core release record documents the HooHash V110 hard fork. citeturn163555view2turn756673search2

OpenLibm was examined at `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`; upstream describes OpenLibm as a portable standalone math library intended for consistency across systems. citeturn163555view3turn536431search4

The official BLAKE3 repository and C implementation documentation establish x86 SIMD runtime dispatch behavior. citeturn536431search3turn536431search5

NVIDIA primary references used here are the CUDA Programming Guide compute-capability tables, CUDA floating-point/math documentation, the NVCC compiler-driver documentation, the IEEE-754/FMA technical note, and Nsight Compute CLI documentation. citeturn756673search4turn536431search0turn536431search1turn536431search2turn756673search5

### Final engineering disposition

The next implementation step should **not** be a speculative HooHash kernel rewrite. The highest-value immediate work is a measurement branch that captures deterministic RTX 3060 stage timing, compiler register/spill data, Nsight profiles, exact compiler flags, and a complete cold/warm benchmark manifest while retaining full 32-byte parity and mandatory parent CPU rechecking.

The first optimization candidates should be confirmed job-invariant work reuse, allocation/context reuse experiments, block/batch tuning, register-lifetime cleanup, and CPU scheduling studies. Arithmetic reassociation, fast math, approximate transcendental functions, reduced precision, or altered FMA behavior should remain deferred because their consensus risk is disproportionate to the presently unmeasured benefit. NVIDIA's documentation confirms both the weak FP64 ratio of CC 8.6 and the bit-level significance of FMA/fast-math behavior, while the PEPEPOW project evidence requires exact full-digest parity. citeturn756673search4turn536431search0turn536431search2turn217819view3

No specific speedup is claimed by this report.