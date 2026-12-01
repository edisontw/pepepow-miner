# PEPEPOW Miner — Persistent CUDA Engine

**Document:** `docs/research/04_PERSISTENT_CUDA_ENGINE.md`  
**Research date:** 2026-11-30 (Asia/Taipei)  
**Scope:** Phase II Research 04 only  
**Examined miner `main`:** `3f0b6b1a3f141328694b0fad19ce9cfcb921130d`  
**Examined Desktop Alpha PR #61 HEAD:** `5ec451290fb8f48c896108a39a879acc47201d74`  
**Pinned PEPEPOW Core recorded by the repository:** `bc08108ceccd957c79040dc7fedc1d56d8d47f97`  
**Pinned OpenLibm v0.8.7 recorded by the repository:** `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`  ([R5](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/docs/DEVELOPMENT_STATUS.md))

The originating sandbox attachment is not hosted by this repository; this checked-in Markdown file is the preserved repository copy.

**Integration update (2026-11-30):** This report examined miner main `3f0b6b1a3f141328694b0fad19ce9cfcb921130d` and PR #61 HEAD `5ec451290fb8f48c896108a39a879acc47201d74`. PR #61 was subsequently merged as `395f3989c641ac26f34ef8088e78c5e3be38b6a2`; the current miner main reviewed here is `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49` after PRs #62 and #63. These later status updates do not replace the report’s historical examined revisions or runtime evidence. See the [research integration ledger](../RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review).

This research run covers **Research 04 only** and follows the attached Phase II brief, including its requirements to preserve current acceptance-gate status, keep historical live-pool evidence separate from later profiling, distinguish verified evidence from inference/design, retain the one-shot CUDA baseline, and preserve mandatory complete CPU candidate verification. [source gap: the Owner-supplied research brief is not included in this repository]

Evidence labels used throughout this document:

- **VERIFIED SOURCE** — directly established by inspected repository source, an immutable repository revision, or primary vendor/OS documentation.
- **VERIFIED EXPERIMENT** — directly established by a checked-in validation record or an exact-head pull-request validation record. No new physical experiment was run for this research document.
- **ENGINEERING INFERENCE** — a conclusion inferred from verified code structure or timing boundaries, but not itself measured.
- **PROPOSED DESIGN** — an implementation recommendation that does not describe the current product.
- **UNKNOWN / REQUIRES TESTING** — not established by the available evidence and must not be presented as fact.

## Executive summary and evidence baseline

The current PEPEPOW Miner CUDA path is a **one-shot isolated child-process engine**. The parent constructs an immutable request, launches `cuda_hoohash_v110_bounded_search`, polls for completion, requests cancellation through a temporary file, reads a bounded JSON result file, validates the returned nonce coverage and candidate data, and then independently recomputes every returned GPU candidate with the parent-side pinned-Core CPU implementation before accepting it. The CUDA helper itself also invokes a pinned-Core CPU oracle for candidate verification before publication. This creates two CPU verification boundaries, with the **parent-side full 32-byte digest/header comparison remaining the final trust boundary**.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R18](https://github.com/edisontw/pepepow-miner/pull/37), [R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

The current helper already performs useful **within-invocation reuse**. It allocates device buffers once, transfers the 80-byte header and 32-byte target once, derives the nonce-independent matrix seed, builds the 4,096-element/32 KiB FP64 matrix once, and reuses that matrix across all bounded batches within the same helper invocation. Its current result schema reports `job_prepare_us`, `gpu_kernel_us`, `host_to_device_us`, `device_to_host_us`, and `cpu_candidate_recheck_us`. PR #61 adds parent-side process timing for child startup, child wait, child cleanup, result read/decode, and the final parent CPU candidate recheck.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu), [R4](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_result_decoder.hpp), [R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp))

The most important timing result of this audit is a **measurement-boundary correction rather than a performance claim**. `cuda_child_wait_us` is an outer wall-clock interval from immediately after process launch until the helper exits. It therefore contains CUDA initialization, device selection, allocations, event creation, job preparation, transfers, kernel work, helper-side CPU-oracle work, buffer release, result serialization, and any uninstrumented waits occurring while the helper is alive. The nested helper timing values are therefore **not additive peers** of `cuda_child_wait_us`; they overlap it. Likewise, `cuda_child_startup_us` measures the parent's `child.start()` operation—process creation, containment setup, assignment and resume—not CUDA context/runtime initialization occurring after the executable starts.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R18](https://github.com/edisontw/pepepow-miner/pull/37))

The helper does **not** separately time `cudaGetDeviceCount`, `cudaSetDevice`, `SearchDeviceBuffers::allocate`, CUDA event creation, or `SearchDeviceBuffers::release`. The allocations are performed before the helper initializes its current timing counters, while deallocation happens before result publication. Consequently, the repository currently does **not** prove that process creation, CUDA context initialization, allocation, matrix construction, IPC, or any one of those components is the dominant bottleneck.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

The recommended architecture is a **persistent subprocess per physical CUDA device**, not an in-process CUDA library. It preserves the current process-isolation and recovery boundary while making CUDA process/runtime state, device ownership, device buffers, CUDA events, and current-job matrix state reusable across multiple requests. The existing one-shot engine should remain compiled, continuously tested, and available both as an A/B baseline and as an automatic fallback. This recommendation is a design hypothesis: **persistent execution must demonstrate value through controlled A/B measurements on the Owner RTX 3060 and must not be assumed faster merely because initialization is amortized**.

The recommended control plane is a **versioned, length-prefixed framed protocol over dedicated anonymous pipes/stdin-stdout equivalents**, with strict frame-size limits, a single owning parent, one persistent helper per GPU, monotonic session/job generations, explicit request IDs, bounded in-flight work, and parent-owned nonce allocation. Shared memory is not justified for the initial implementation because the control payload is small and the current workload already retains its 32 KiB matrix in GPU memory during an invocation; shared memory would add lifecycle, synchronization, ACL and cleanup complexity without measured evidence of a pipe bottleneck. The current source confirms that the matrix itself is 4,096 doubles and that only compact candidate data is copied back.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

Windows process-tree containment should preserve the implementation already present in current `main`/PR #61: create a Job Object, set `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, create the child suspended, assign it to the Job Object, and only then resume it. This means the historical Phase II snapshot's statement that Job Object containment was “under development” has been superseded by inspected current source. Microsoft documents that the kill-on-close limit terminates associated processes when the final job handle is closed, and that `TerminateJobObject` terminates the processes associated with the job as a unit.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R9](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_basic_limit_information), [R8](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects))

Linux already creates a separate process group and uses group-wide `SIGTERM`/`SIGKILL` for explicit cleanup, including descendant cleanup. The inspected code does **not** set `PR_SET_PDEATHSIG`; therefore parent crash or parent `SIGKILL` is not equivalent to the explicit cleanup path. The persistent Linux child should set `PR_SET_PDEATHSIG` after `fork()` and before `execve()`, verify that the expected parent is still alive to close the documented race, and continue to use its process group for explicit tree-wide cancellation. Linux documents `PR_SET_PDEATHSIG` as the mechanism for delivering a configured signal when the creating parent thread dies.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R10](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html))

CUDA streams, pinned host memory, asynchronous transfers, and CUDA Graphs are **secondary experiments**, not prerequisites for persistence. NVIDIA documents that asynchronous host/device copies require page-locked host memory and that copy/compute overlap additionally depends on hardware capability and stream usage; NVIDIA also cautions that pinned memory is scarce and that pinning itself is heavyweight. CUDA Graphs can reduce repeated CPU launch overhead for stable workflows, but the current HooHash batch contains several kernels, synchronization/candidate readback, cancellation boundaries and job-dependent inputs. These techniques should be introduced only after persistent-process profiling demonstrates a material launch/transfer component and correctness/cancellation tests remain green.  ([R11](https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/), [R12](https://docs.nvidia.com/cuda/cuda-programming-guide/04-special-topics/cuda-graphs.html))

The repository baseline remains unchanged by this research: G0 is PASS, G1–G5 are not formally accepted, Distribution License Compliance remains separate, PR #61 is a draft, and the recorded CUDA evidence is bounded rather than a G4 acceptance claim. PR #61 also explicitly says its change preserves CUDA CPU digest rechecks, performs no consensus/kernel rewrite, and does not claim G1–G5 or distribution-license acceptance.  ([R5](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/docs/DEVELOPMENT_STATUS.md), [R17](https://github.com/edisontw/pepepow-miner/pull/61))

## Current implementation audit

### Repository and dependency state

`docs/DEVELOPMENT_STATUS.md` at the examined PR #61 revision records `main` as `3f0b6b1a3f141328694b0fad19ce9cfcb921130d`. The main commit itself is the documentation commit that added the English research translations and research index. PR #61 currently contains eight commits over `main`, with the latest visible commit `5ec4512`; its review record identifies the reviewed revision as `5ec451290f`, and all immutable raw-source inspection in this report uses the full SHA `5ec451290fb8f48c896108a39a879acc47201d74`.  ([R5](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/docs/DEVELOPMENT_STATUS.md), [R1](https://github.com/edisontw/pepepow-miner/commit/3f0b6b1a3f141328694b0fad19ce9cfcb921130d), [R17](https://github.com/edisontw/pepepow-miner/pull/61))

The current development-status record pins PEPEPOW Core to `bc08108ceccd957c79040dc7fedc1d56d8d47f97` and OpenLibm v0.8.7 to `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`; it also records the Windows portable-C OpenLibm patch hash. CUDA PRs #35–#38 are recorded as merged and as adding matrix/full-digest validation and offline bounded search with mandatory full-digest CPU candidate recheck without passing G4.  ([R5](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/docs/DEVELOPMENT_STATUS.md))

The existing research documents 01–03 are historical research/planning snapshots, not current implementation truth. Research 01 defines the HooHash V110 80-byte header, zero-nonce matrix seed, 64×64 FP64 matrix, and complete-digest correctness requirement. Research 02 recommends one worker per GPU, generation fencing, parent-side CPU canonical validation, and measurement before optimization. Research 03 explicitly states that planning does not establish implementation or acceptance. Current source and current validation evidence therefore take precedence.  ([R13](https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/01_CORE_TECHNICAL_RESEARCH.en.md), [R14](https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/02_ARCHITECTURE_PERFORMANCE.en.md), [R15](https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/03_PRODUCT_DEVELOPMENT_PLAN.en.md))

### One-shot parent lifecycle

**VERIFIED SOURCE.** At PR #61 HEAD, `search_cuda_with_process()` validates the engine/oracle paths, batch size, timeout and requested nonce range. For each process invocation it creates a temporary directory containing `result.json`, `child.stderr`, and `cancel.request`; builds command-line arguments containing the exact header, nonce start/count, target, batch size, timeout, CPU-oracle path, and cancel-file path; starts one `CudaChildProcess`; polls it every 10 ms; and creates the cancellation file if cancellation or deadline expiry occurs. After the configurable cancellation grace, the parent force-terminates the child tree. The result JSON is bounded to 1 MiB before decoding.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp))

The current source may enter another helper invocation only if a helper returns a partial timeout result with nonzero progress. In the normal exhaustive/found path, one child receives the remaining requested range and internally divides it into bounded GPU batches. Therefore the historical shorthand “per-batch child process” is not precise for the inspected implementation: the child is **per bounded-search invocation**, while the helper itself performs multiple `batch_size` GPU batches. The parent default is `128`, rejects values above `256`, and the helper advances `processed_count` in batch-sized increments.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

The current process interface is file-oriented IPC: request parameters travel through command-line arguments, normal output and diagnostics travel through temporary result/stderr files, and cancellation is requested by touching a temporary file. This model is bounded and simple, but it cannot support a process that remains alive across multiple requests without introducing a new control channel.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp))

### Helper lifecycle and CUDA resource ownership

**VERIFIED SOURCE.** `runBoundedSearch()` checks the configured CPU oracle, installs cancellation signal handlers, calls `cudaGetDeviceCount`, selects CUDA device 0 with `cudaSetDevice`, and constructs `SearchDeviceBuffers`. Current buffer allocation is explicit in `SearchDeviceBuffers::allocate()`.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

| Buffer | Current size / rule | Lifetime in current helper |
|---|---:|---|
| `header` | 80 bytes | One helper invocation |
| `target` | 32 bytes | One helper invocation |
| `first_passes` | `batch_capacity × 32` bytes | One helper invocation |
| `matrix_seed` | 32 bytes | One helper invocation |
| `matrix` | `4096 × sizeof(double)` = 32 KiB | One helper invocation |
| `digests` | `batch_capacity × 32` bytes | One helper invocation |
| `candidate_count` | 4 bytes | One helper invocation |
| `candidate_nonces` | `batch_capacity × 4` bytes | One helper invocation |
| `candidate_digests` | `batch_capacity × 32` bytes | One helper invocation |

The helper then transfers the header and target synchronously with `cudaMemcpy`, creates CUDA events, derives the zero-nonce matrix seed, builds the matrix once, calls `cudaDeviceSynchronize()`, and enters its search loop. Each bounded batch launches `prepareHashInputs`, `calculateDigests`, clears candidate count, launches `collectTargetCandidates`, transfers the candidate count and any candidate nonce/digest payloads to the host, waits on the recorded CUDA event, and accumulates `gpu_kernel_us`.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

The matrix generation is job-invariant within the helper invocation. `prepareHashInputs<<<1,1>>>` constructs the matrix seed from the header with nonce zeroed; `generateMatrix<<<1,1>>>` populates the 4,096-double matrix; the batch loop subsequently consumes the same matrix. The emitted JSON reports `matrix_cache.builds = 1`, `reuses = batch_count - 1`, and describes its key as the “80-byte header with nonce bytes 76..79 zeroed.”  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

At the end of the invocation, `SearchDeviceBuffers::release()` calls `cudaFree` on candidate buffers, digest buffer, matrix, matrix seed, first-pass buffer, target and header. Since the helper then exits, CUDA Runtime/process state cannot be reused by the next one-shot invocation.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

**ENGINEERING INFERENCE.** A persistent helper can potentially remove repeated OS process setup, CUDA process/runtime initialization, device allocation/free, CUDA-event creation/destruction, and matrix rebuilding when consecutive searches have the same matrix identity. It can also reuse buffer capacity across different jobs. That establishes an optimization *opportunity*, not its magnitude; the relative cost remains unmeasured.

### Candidate verification path

**VERIFIED SOURCE.** Candidate verification is intentionally redundant. Within the CUDA helper, `CoreOracleRechecker::recheck()` creates a temporary transcript, starts the configured CPU oracle as another process, requests CPU hashes spanning the candidate interval, reads the transcript, compares all 32 digest bytes, and then verifies the target. A candidate is not published by the helper when the oracle returns a digest mismatch or target reject.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

On Windows this helper-side oracle uses another `CreateProcessA`; on Linux it uses `fork()` followed by `execv()`. Its measured `cpu_candidate_recheck_us` therefore includes the oracle process startup, transcript generation/read and comparison when candidates exist.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

**VERIFIED SOURCE.** The parent does not trust helper-side verification as sufficient. When `decode_cuda_search_result()` returns `Found`, the parent calls `cpu.search(header, target, gpu_candidate->nonce, 1, ...)`, measures this as `parent_cpu_candidate_recheck_us`, and requires `SearchStatus::Found`, a candidate object, full `digest` equality, and full `header` equality. Only the CPU-verified object is returned.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R18](https://github.com/edisontw/pepepow-miner/pull/37))

**PROPOSED DESIGN.** The first persistent implementation should preserve **both** verification layers to minimize simultaneous semantic changes. A later ADR may evaluate whether the helper-side oracle subprocess is redundant; that future decision must not weaken the parent-side full 32-byte CPU verification.

### Timing boundaries and overlap

PR #61 exposes useful timing fields, but they have nested semantics. The decoder itself accepts five helper timing fields—job preparation, kernel, H2D, D2H and helper CPU recheck—while the parent separately accumulates process and final CPU-recheck timings.  ([R4](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_result_decoder.hpp), [R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp))

| Timing field | Where measured | What it actually contains | Overlap / limitation | Classification |
|---|---|---|---|---|
| `cuda_child_startup_us` | Parent around `child.start()` | OS/process/containment launch work | Does **not** measure CUDA initialization after child starts | VERIFIED SOURCE |
| `cuda_child_wait_us` | Parent after `start()` until child exit | Entire live-child wall interval | Contains all helper timings and uninstrumented helper work | VERIFIED SOURCE |
| `cuda_child_cleanup_us` | Parent around `child.cleanup()` | Job/process-group cleanup, handles/reaping | Normally after exit was observed | VERIFIED SOURCE |
| `cuda_result_read_decode_us` | Parent | Result-file read + JSON validation | Child file-writing cost remains inside child wait | VERIFIED SOURCE |
| `job_prepare_us` | Helper | Matrix-seed/matrix kernels + `cudaDeviceSynchronize()` | Excludes CUDA discovery, selection, allocations, event creation, H2D header/target | VERIFIED SOURCE |
| `gpu_kernel_us` | CUDA events | Per-batch event-bracketed kernel/memset sequence | Device interval, not request wall time | VERIFIED SOURCE |
| `host_to_device_us` | Helper host clock | 80-byte header + 32-byte target `cudaMemcpy` | Only these copies | VERIFIED SOURCE |
| `device_to_host_us` | Helper host clock | Candidate count plus candidate nonce/digest copies | Candidate dependent | VERIFIED SOURCE |
| `cpu_candidate_recheck_us` | Helper host clock | Child-side Core oracle verification | Includes spawned oracle activity | VERIFIED SOURCE |
| `parent_cpu_candidate_recheck_us` | Parent | Parent `cpu.search` canonical recheck | Occurs after helper exit and result decode | VERIFIED SOURCE |
| CUDA discovery/context/allocation | Not separately timed | `cudaGetDeviceCount`, `cudaSetDevice`, `cudaMalloc`s | Buried in child wait residual | VERIFIED SOURCE / UNKNOWN COST |
| Device buffer release | Not separately timed | Multiple `cudaFree`s | Buried in child wait residual | VERIFIED SOURCE / UNKNOWN COST |
| Result serialization/write | Not separately timed | JSON formatting/output | Buried in child wait residual | VERIFIED SOURCE / UNKNOWN COST |

The source establishes those boundaries directly. `cuda_child_wait_us` begins after `child.start()` and ends after `child.poll()` observes termination, while helper timings execute entirely within the helper's lifetime.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

A useful derived diagnostic is therefore an **outer residual**, not a direct initialization measurement:

```text
outer_child_residual_us =
    cuda_child_wait_us
  - job_prepare_us
  - gpu_kernel_us
  - host_to_device_us
  - device_to_host_us
  - cpu_candidate_recheck_us
```

**ENGINEERING INFERENCE.** The residual can reveal that material time is unaccounted for, but it must **not** be labeled “CUDA initialization time.” It may include argument parsing, CUDA runtime startup, device discovery, allocation/event setup, host-side batch-loop work, unbracketed synchronization, result serialization, allocation release, filesystem effects and scheduling/polling latency.

### Process containment audit

**Windows — VERIFIED SOURCE.** Current source creates a Job Object, sets `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, uses `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` to constrain inherited handles, launches with `CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT`, calls `AssignProcessToJobObject`, then calls `ResumeThread`. Force termination calls `TerminateJobObject`, and normal object teardown also terminates/waits on the job before closing handles.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp))

Microsoft's Job Object documentation confirms that Job Objects manage process groups as a unit; by default child processes created by associated processes remain associated unless breakaway behavior is configured. The kill-on-close limit causes associated processes to terminate when the last Job Object handle is closed.  ([R9](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_basic_limit_information), [R8](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects))

**Linux — VERIFIED SOURCE.** The child calls `setpgid(0, 0)` before `execv`, the parent attempts `setpgid(pid, pid)`, normal terminate sends `SIGTERM` to `-pid`, and final cleanup sends `SIGKILL` to the same process group before `waitpid()` reaps the leader. This establishes explicit parent-driven tree containment. The code shown contains no `prctl(PR_SET_PDEATHSIG, ...)`.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp))

**PROPOSED DESIGN.** A persistent Linux child should therefore add parent-death protection in addition to, not instead of, process-group containment.

## Architecture alternatives and ADR

### Alternative comparison

| Alternative | Portability | Cancellation / recovery | Fault isolation | Performance opportunity | Security / attack surface | Maintenance / packaging | Testability | Recommendation |
|---|---|---|---|---|---|---|---|---|
| Current one-shot child | High; already Win/Linux | Strong forced kill; simple state | Strong | Repeats startup/CUDA/allocation/job preparation | Small local file/argv interface | Already implemented | Excellent baseline | **Keep baseline/fallback** |
| Persistent CUDA subprocess | High with OS-specific launcher | Strong with CANCEL + bounded kernels + force kill | Strong | Reuse process, CUDA state, buffers, events, same-job matrix | Parent-child local channel | Moderate | High with fake protocol child | **Recommended** |
| In-process CUDA library | Source-portable but CUDA-coupled | Harder recovery from fatal/stuck driver state | Weak | Eliminates IPC/process launch | No IPC endpoint | Tighter ABI/build coupling | Lower fault-isolation coverage | **Do not make default** |
| Shared-memory IPC | OS-specific mapping details | Needs separate signaling channel | Strong | Useful for genuinely large payloads | Mapping lifetime/ACL concerns | High complexity | Moderate | **Defer** |
| Framed stdin/stdout / anonymous pipes | Native equivalents on Win/Linux | Natural duplex control path | Strong | Low overhead for compact messages | Handles/FDS can be tightly inherited | Low/moderate | Excellent | **Recommended transport** |
| Local sockets / Windows named pipes | Requires endpoint implementation/policy | Good asynchronous control | Strong | Similar control-plane capability | Namespace/ACL/authentication concerns | Moderate/high | High | **Defer until daemon/multi-client need** |

**ENGINEERING INFERENCE.** The current data path does not resemble a bulk IPC workload. A job contains an 80-byte header, 32-byte target and control metadata; GPU output is candidate-oriented rather than copying every digest back. The 32 KiB matrix remains device-resident during current helper batches. That makes shared memory a poor first target unless profiling later demonstrates pipe serialization to be material.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

**ENGINEERING INFERENCE.** In-process CUDA would maximize direct-call efficiency, but it deliberately discards the isolation boundary already implemented through Job Objects/process groups, bounded decoding, forced termination and canonical parent validation. The repository's current architecture gives process isolation real engineering value; removing it should require substantially stronger evidence than an assumed IPC saving.

### ADR draft

**Title:** Persistent isolated CUDA engine with one-shot fallback

**Status:** Proposed

**Context:** Current CUDA execution is correctness-oriented and isolated but recreates a CUDA helper process and its CUDA-owned resources for each bounded-search invocation. PR #61 adds outer process timing and nested helper timing, yet does not isolate initialization/allocation/free costs. Historical live-pool and later localhost measurements were produced under different conditions and therefore cannot establish which setup cost explains any observed throughput gap.  ([R17](https://github.com/edisontw/pepepow-miner/pull/61))

**Decision:** Introduce an engine boundary:

```text
ICudaEngine
├── OneShotCudaEngine
└── PersistentCudaProcessEngine
```

Use one persistent child process per selected physical CUDA device. The child owns that device for its lifetime, initializes CUDA once, retains reusable allocations/events, caches at most the active job's matrix initially, runs one `SEARCH` request at a time in protocol v1, and communicates through a bounded framed pipe protocol. The parent retains ownership of session/job generations, nonce allocation, deadlines, final CPU recheck, submission eligibility, restart policy and fallback.

**Consequences:** The design can amortize repeated setup if those costs prove material while retaining fault isolation. It introduces a protocol state machine, persistent-resource lifetime management and cache invalidation rules. Performance benefit remains **UNKNOWN / REQUIRES TESTING**.

**Rejected for the initial implementation:** making CUDA in-process by default; shared-memory data transport; multiple simultaneously active SEARCH requests on one GPU; a persistent helper-side CPU-oracle daemon; mandatory CUDA Graph use; remote or multi-client protocol exposure.

### Why framed pipes first

**PROPOSED DESIGN.** Use two dedicated unidirectional pipes—parent→child and child→parent—and a separate bounded stderr path. On Windows, place only the required child handles in the existing inherited-handle allowlist; on Linux, close unrelated file descriptors before `execve()` and use close-on-exec for parent-only ends.

The framing protocol should have a fixed-size binary envelope followed initially by UTF-8 JSON. JSON keeps protocol development inspectable and supports deterministic fixture generation; the binary envelope lets the receiver validate magic, version and payload length before allocating based on child-controlled data.

Proposed envelope:

```text
offset  size  field
0       4     magic = "PPCE"
4       2     protocol_major
6       2     protocol_minor
8       2     message_type
10      2     flags
12      4     payload_length_le
16      8     request_id_le
24      8     session_generation_le
32      8     job_generation_le
40      4     payload_crc32c (optional; zero if disabled)
44      4     reserved = 0
48      N     UTF-8 JSON payload
```

**PROPOSED DESIGN.** Use an initial **64 KiB normal frame limit** with a **1 MiB absolute implementation cap**. These values are safety-oriented proposed limits, not measured performance optima. The receiver must reject invalid magic/version/length before payload allocation. Parent and child must both cap queued frames and queued decoded events.

## Recommended persistent engine design

### Ownership and lifetime rules

The core rule is that each mutable resource has exactly one authoritative owner.

| Resource / state | Owner | Lifetime | Rule |
|---|---|---|---|
| Mining session generation | Parent controller | Mining session | Child may echo but never author it |
| Job generation | Parent scheduler | Job eligibility epoch | Increment on every scheduler replacement |
| Nonce allocator | Parent scheduler | Job generation | Child never creates its own ranges |
| Persistent helper process | `PersistentCudaProcessEngine` | Engine instance | One process per selected GPU |
| Windows Job Object / Linux PGID | Parent wrapper | Engine instance | Survives until child fully reaped |
| CUDA device/runtime state | Child | Engine instance | Device selected once in v1 |
| Reusable device buffers | Child | Engine/capacity epoch | Grow only at safe idle point |
| CUDA events/stream | Child | Engine instance | Reused, destroyed at shutdown |
| Immutable job snapshot | Child | Job generation | Never mutated while active kernel uses it |
| Matrix cache | Child | Matrix identity | Never keyed solely by pool job ID |
| Request state | Parent/child correlation | Search request | Exactly one active SEARCH per helper in v1 |
| Candidate acceptance | Parent | Request | Mandatory full CPU recomputation |
| Submission eligibility | Parent controller | Dynamic | Never delegated to GPU helper |

The persistent helper must never reference mutable controller/Stratum state. `LOAD_JOB` serializes a complete immutable snapshot. New work creates a new generation rather than mutating the state underlying an active batch.

### Device identity

**VERIFIED SOURCE.** The present helper is effectively fixed to CUDA device 0 and reports device index, name and compute capability. CUDA's device-property API also exposes a 16-byte UUID and PCI domain/bus/device identity, while `cudaDeviceGetPCIBusId` supplies the PCI Bus ID string. Runtime ordinal alone is therefore weaker than the identities available from the CUDA API.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu), [R16](https://docs.nvidia.com/cuda/cuda-runtime-api/cuda_runtime_api/structcudaDeviceProp.html))

**PROPOSED DESIGN.** The handshake should return:

```json
{
  "device_selector": {
    "requested_ordinal": 0
  },
  "device_identity": {
    "uuid": "hex-if-available",
    "pci_bus_id": "domain:bus:device.function-if-available",
    "runtime_ordinal": 0,
    "name": "...",
    "compute_capability": "8.6"
  }
}
```

Prefer UUID for persistent binding when available; retain PCI Bus ID and runtime ordinal for diagnostics and startup selection. After a restart, if the returned physical identity no longer matches the configured GPU, fail closed rather than silently executing on another device.

### Matrix cache identity

The current HooHash implementation derives the matrix from the 80-byte header with nonce bytes 76–79 zeroed. Existing Research 01 documents that rule, and the current CUDA helper independently emits the same cache-key description.  ([R13](https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/01_CORE_TECHNICAL_RESEARCH.en.md), [R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

**PROPOSED DESIGN.** Do not use a pool job ID, generation number or target alone as a matrix key. Build a local non-consensus cache key over the canonical matrix input and algorithm identity:

```text
MatrixKeyV1 =
    BLAKE3(
        "PEPEPOW-HOOHASH-V110-MATRIX\0" ||
        pinned_core_sha_bytes ||
        header80_with_nonce_76_79_zeroed
    )
```

The helper must continue deriving the actual HooHash matrix from the canonical HooHash seed; `MatrixKeyV1` is only a cache discriminator.

Include `algorithm_id` and pinned-Core/build identity in cache metadata so a later implementation cannot reuse state across incompatible algorithm revisions. Start with a **single-entry active-job cache** rather than an LRU. Same job ID is not sufficient for a hit; different job IDs may legitimately share the matrix only if the canonical matrix input matches exactly.

### Session and job generation fencing

PR #61 adds diagnostics around connection/session generations, job generations, candidates, submissions, stale work and reconnect state. Persistent IPC should extend those identities into the CUDA helper rather than creating a separate unstamped work queue.  ([R17](https://github.com/edisontw/pepepow-miner/pull/61))

Required rules:

```text
Parent:
  session_generation changes when mining-session identity changes.
  job_generation changes on every scheduler job replacement.
  request_id is unique within one engine_instance_id.

Child:
  accepts SEARCH only for its loaded
  (session_generation, job_generation).
  echoes engine_instance_id, both generations and request_id
  in every terminal result.

Parent on result:
  reject if engine_instance_id differs.
  reject if session_generation differs.
  reject if job_generation differs from the request snapshot.
  reject if request_id is unknown or already terminal.
  validate range/candidate contract.
  perform mandatory CPU full-digest recheck.
  independently check current submit eligibility.
```

A matching job generation does **not** prove that a share is currently submit-eligible. The controller must retain the final eligibility decision because connectivity, replacement/grace policy or other state may have changed while GPU/CPU work was completing.

### Nonce allocation and crash semantics

**PROPOSED DESIGN.** Nonce allocation remains parent-owned. Every search carries an exact half-open interval:

```text
[nonce_start, nonce_start + nonce_count)
```

The child reports `processed_count` and `next_nonce` as evidence only. It cannot extend the range.

For a cooperative cancellation with an authenticated terminal response, the scheduler may continue from `nonce_start + processed_count` if the job is still eligible.

For an abrupt child loss, the last exact processed position is uncertain. Protocol v1 should therefore mark the **entire reserved in-flight range consumed for scheduling purposes** and reserve a fresh non-overlapping range after recovery. This can waste some nonce space but avoids accidentally repeating GPU work or producing duplicate submission ambiguity. Reissuing an uncertain suffix should require a future durable-progress design and separate evidence.

The existing implementation already performs widened nonce-space checks and rejects wraparound. Persistence must preserve that invariant.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

### Backpressure and boundedness

Protocol v1 should deliberately avoid deep queues:

```text
active SEARCH per helper:          1
queued future SEARCH requests:     0
candidate records per result:      <= 256
single normal frame:               <= 64 KiB
absolute frame cap:                <= 1 MiB
stderr retained per incident:      bounded
heartbeat/control queue:           fixed small ring
```

The `<=256` candidate bound aligns with the current decoder's explicit `max_candidates = 256`.  ([R4](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_result_decoder.hpp))

No future SEARCH should be queued behind the active one in v1. A rapid Stratum replacement would make queued work stale before execution and would impede control messages. `CANCEL`, heartbeat and `SHUTDOWN` must have bounded control-path availability independent of work submission.

### Cancellation, heartbeat and deadlines

The current helper checks cancellation and deadline before batches, after GPU completion and around CPU verification; it does not modify the HooHash kernel to poll a host cancellation flag.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

**PROPOSED DESIGN.** Preserve batch-boundary cooperative cancellation initially:

1. Parent sends `CANCEL(request_id, reason, superseding_generation)`.
2. A dedicated child control thread sets an atomic cancellation request.
3. The currently launched bounded batch completes.
4. Before publishing candidates, the worker observes cancellation and suppresses old-work publication.
5. The child returns a terminal `CANCELLED`.
6. If acknowledgement does not arrive within configured grace, the parent force-terminates the contained process tree.

Do not add mapped host cancellation flags inside consensus-sensitive kernels until profiling demonstrates that batch-boundary latency is inadequate and full differential validation proves the change safe.

**PROPOSED DESIGN.** Heartbeat handling should be independent of the worker:

```text
PING  -> PONG

PONG:
  engine_instance_id
  process_state
  active_request_id or null
  active_job_generation or null
  last_batch_completed_monotonic_us
  cuda_error_latched
```

Use monotonic clocks only. Heartbeat proves process/control-thread liveness, not CUDA progress. A terminal request deadline plus cancellation grace remains authoritative. Heartbeat period and missed-heartbeat thresholds remain **UNKNOWN / REQUIRES TESTING** and should be selected from measured latency distributions rather than copied from an arbitrary timeout.

### Crash recovery and restart policy

On EOF, invalid framing, child exit, fatal CUDA error, protocol violation or failure to obey forced-shutdown deadlines:

```text
1. Mark engine instance DEAD.
2. Mark active request ENGINE_LOST.
3. Refuse any later result from that engine_instance_id.
4. Kill/reap the entire contained process tree.
5. Invalidate all child-side matrix/buffer/device-state assumptions.
6. Restart after bounded backoff.
7. Re-negotiate protocol.
8. Re-check physical device identity.
9. Reload the current immutable job.
10. Allocate a fresh nonce range.
11. After the restart budget is exhausted,
    fall back to OneShotCudaEngine or disable CUDA.
```

Restart attempts must be bounded to prevent a packaging/driver failure from becoming a rapid process crash loop. The existing diagnostics should record restart count, exit code/error class, device identity, active request/generation, last completed batch and fallback decision.

### Windows containment for persistence

The existing Windows launch pattern should be reused, not rewritten: create the Job Object, set kill-on-close, restrict inherited handles, launch suspended, assign to the job and resume only after assignment succeeds. For persistence, replace the NUL stdin/result-file communication handles with exactly the pipe handles required by the protocol, while keeping stderr separate and bounded.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R8](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects))

The parent keeps the Job Object handle for the entire engine lifetime. Routine stop uses protocol `SHUTDOWN`; a missed deadline escalates to `TerminateJobObject`. Closing the final Job Object handle remains a containment backstop, not the normal shutdown path.

### Linux parent-death and process tree handling

**PROPOSED DESIGN.**

```cpp
pid_t expected_parent = getpid();
pid_t pid = fork();

if (pid == 0) {
    setpgid(0, 0);

    if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0)
        _exit(126);

    // Parent may have died between fork() and prctl().
    if (getppid() != expected_parent)
        _exit(126);

    dup2(parent_to_child_read, STDIN_FILENO);
    dup2(child_to_parent_write, STDOUT_FILENO);
    dup2(stderr_fd, STDERR_FILENO);
    close_unneeded_fds();

    execv(engine_path, argv);
    _exit(127);
}
```

Linux documents that `PR_SET_PDEATHSIG` delivers the configured signal when the parent thread dies, that the setting is configured by `prctl`, and that some exec/security transitions can affect its persistence. The parent-race check is necessary because a parent that has already died before `PR_SET_PDEATHSIG` is established will not retroactively cause the signal to be delivered.  ([R10](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html))

Use `SIGKILL` for **unexpected parent death**, where no controller remains to orchestrate cleanup. For explicit normal stop, use `SHUTDOWN`, then group-wide `SIGTERM`, then `SIGKILL` after grace. PDEATHSIG applies directly to the helper; if future helpers spawn long-lived children, tree behavior must be re-audited instead of assuming PDEATHSIG alone controls every descendant.

### CUDA resource strategy

**PROPOSED DESIGN.** Persistent startup:

```text
process start
  -> protocol HELLO/NEGOTIATE
  -> cudaGetDeviceCount
  -> select requested device
  -> cudaSetDevice
  -> read UUID / PCI identity / properties
  -> create reusable stream/events
  -> allocate baseline device buffers
  -> READY
```

The first persistent implementation should preserve current synchronous/default-stream semantics wherever practical. The migration objective is **lifetime and IPC**, not simultaneous kernel optimization.

For each job:

```text
LOAD_JOB
  -> validate generations and payload
  -> derive canonical matrix key
  -> if cache miss:
         update device header/target
         derive matrix seed
         build 32 KiB matrix
     else:
         update only job data that actually changed
  -> JOB_READY
```

For each search:

```text
SEARCH
  -> validate exact nonce interval
  -> process bounded sub-batches
  -> check cancellation/deadline between sub-batches
  -> helper-side CPU oracle for candidate(s)
  -> RESULT
  -> parent-side canonical CPU recheck
```

Graceful cleanup:

```text
SHUTDOWN
  -> cancel or complete active bounded sub-batch
  -> discard unpublished cancelled candidates
  -> synchronize only as required for safe teardown
  -> destroy CUDA events/streams
  -> free buffers
  -> BYE if transport remains healthy
  -> process exit
```

Fatal CUDA state should normally cause helper exit and process recreation rather than attempting indefinite recovery inside a potentially damaged CUDA runtime instance.

### Streams, asynchronous copies and pinned memory

Current H2D/D2H operations use synchronous `cudaMemcpy`. NVIDIA documents that `cudaMemcpyAsync` is the nonblocking alternative, that asynchronous transfer involving host memory requires page-locked memory, and that overlapping device transfer with kernel execution on capable devices requires appropriate stream separation. It also cautions against excessive pinned memory.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu), [R11](https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/))

**ENGINEERING INFERENCE.** The current fixed H2D job payload is only 112 bytes—80-byte header plus 32-byte target—and D2H traffic normally consists of the candidate count plus rare candidate data. That code structure makes transfer bandwidth an unlikely target to prioritize ahead of measured setup/kernel costs, but timing rather than intuition must decide.

**PROPOSED DESIGN.** If instrumentation shows a material H2D/D2H component, test persistent preallocated pinned staging buffers plus `cudaMemcpyAsync`; otherwise retain synchronous copies.

### CUDA Graphs

NVIDIA describes CUDA Graphs as a mechanism to define a repeated sequence of operations once and then launch it repeatedly, reducing recurring CPU launch/setup overhead and enabling whole-workflow optimization.  ([R12](https://docs.nvidia.com/cuda/cuda-programming-guide/04-special-topics/cuda-graphs.html), [R16](https://docs.nvidia.com/cuda/cuda-runtime-api/cuda_runtime_api/structcudaDeviceProp.html))

The current repeated batch sequence is graph-shaped:

```text
prepareHashInputs
  -> calculateDigests
  -> cudaMemset(candidate_count)
  -> collectTargetCandidates
  -> candidate readback
```

**PROPOSED DESIGN.** Do not make a graph part of the first persistent implementation. First demonstrate persistent correctness and profile launch overhead. Only if repeated host submission is material should a graph experiment parameterize nonce start/count and preserve the same cancellation/publication boundaries. Full 32-byte parity remains mandatory.

## Implementation contract and diagrams

### C++ interface boundary

```cpp
struct CudaJobSnapshot {
    std::uint64_t session_generation;
    std::uint64_t job_generation;
    Header header;
    Digest target;
    MatrixKey matrix_key;
    SearchClock::time_point eligibility_deadline;
};

struct CudaSearchRequest {
    std::uint64_t request_id;
    std::uint32_t nonce_start;
    std::uint32_t nonce_count;
    std::uint32_t batch_size;
    SearchClock::time_point deadline;
};

struct CudaSearchDiagnostics {
    std::uint64_t engine_instance_id;
    DeviceIdentity device;
    bool cache_hit;

    std::uint64_t protocol_queue_us;
    std::uint64_t job_prepare_us;
    std::uint64_t gpu_kernel_us;
    std::uint64_t host_to_device_us;
    std::uint64_t device_to_host_us;
    std::uint64_t helper_cpu_recheck_us;
    std::uint64_t parent_cpu_recheck_us;
    std::uint64_t request_wall_us;
};

class ICudaEngine {
public:
    virtual ~ICudaEngine() = default;

    virtual EngineStatus start() = 0;
    virtual EngineStatus load_job(const CudaJobSnapshot&) = 0;

    virtual SearchResult search(
        CpuWorkerPool& canonical_cpu,
        const CudaJobSnapshot& snapshot,
        const CudaSearchRequest& request,
        const std::atomic_bool* cancel,
        CudaSearchDiagnostics* diagnostics) = 0;

    virtual void cancel(
        std::uint64_t request_id,
        CancelReason reason) = 0;

    virtual EngineHealth health() const = 0;
    virtual void shutdown(ShutdownMode mode) = 0;
};
```

`OneShotCudaEngine` wraps the current `search_cuda_with_process()` path with minimal semantic change. `PersistentCudaProcessEngine` owns protocol/lifecycle/cache/restart behavior. Both return through the same canonical CPU verification function so engine selection cannot bypass the safety invariant.

### Parent-side invariant pseudocode

```cpp
SearchResult MiningCudaAdapter::search(...) {
    const auto reserved =
        nonce_allocator.reserve(job_generation, requested_count);

    if (!reserved)
        return ExhaustedNonceSpace;

    CudaSearchRequest request{
        .request_id = next_request_id(),
        .nonce_start = reserved->start,
        .nonce_count = reserved->count,
        .batch_size = configured_batch_size,
        .deadline = deadline,
    };

    auto gpu = engine.search(
        cpu_pool,
        job_snapshot,
        request,
        cancel,
        &diag);

    if (gpu.status != Found)
        return gpu;

    if (cancelled() ||
        !controller.job_can_submit(
            job_snapshot.session_generation,
            job_snapshot.job_generation)) {
        return CancelledOrStale;
    }

    // Mandatory trust boundary.
    auto cpu = cpu_pool.search(
        job_snapshot.header,
        job_snapshot.target,
        gpu.candidate->nonce,
        1,
        deadline,
        cancel);

    if (cpu.status != Found ||
        !cpu.candidate ||
        cpu.candidate->digest != gpu.candidate->digest ||
        cpu.candidate->header != gpu.candidate->header) {

        quarantine_engine_result(gpu, diag);
        return Invalid;
    }

    // Re-check because eligibility may have changed during CPU hashing.
    if (!controller.job_can_submit(
            job_snapshot.session_generation,
            job_snapshot.job_generation)) {
        return Stale;
    }

    return cpu;  // Canonical CPU candidate, never raw GPU candidate.
}
```

This matches the existing security direction: the current parent returns the CPU-verified candidate only after full digest/header equality.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R18](https://github.com/edisontw/pepepow-miner/pull/37))

### Process state machine

```mermaid
stateDiagram-v2
    [*] --> Stopped

    Stopped --> Starting: start()
    Starting --> Handshaking: child launched + containment active
    Handshaking --> Idle: READY + device identity verified
    Handshaking --> Dead: init/protocol/device failure

    Idle --> LoadingJob: LOAD_JOB
    LoadingJob --> Ready: JOB_READY
    LoadingJob --> Dead: CUDA/protocol failure

    Ready --> Searching: SEARCH
    Searching --> Ready: EXHAUSTED / FOUND
    Searching --> Cancelling: CANCEL / deadline / superseding generation
    Cancelling --> Ready: CANCELLED
    Cancelling --> Dead: cancellation grace expired

    Ready --> LoadingJob: new job generation

    Idle --> Stopping: SHUTDOWN
    Ready --> Stopping: SHUTDOWN
    Searching --> Cancelling: SHUTDOWN
    Stopping --> Stopped: child clean exit

    Dead --> Starting: bounded restart
    Dead --> Fallback: restart budget exhausted
    Fallback --> [*]
```

A new `engine_instance_id` invalidates every cache and request assumption associated with the previous process.

### Search sequence

```mermaid
sequenceDiagram
    participant S as Scheduler/Controller
    participant E as PersistentCudaProcessEngine
    participant C as CUDA child
    participant G as GPU
    participant O as Helper CPU oracle
    participant P as Parent CPU canonical recheck

    S->>E: load_job(session_gen, job_gen, immutable snapshot)
    E->>C: LOAD_JOB + matrix_key
    C->>G: update job data; build/reuse matrix
    C-->>E: JOB_READY(cache_hit, timings)

    S->>E: search(request_id, nonce range, deadline)
    E->>C: SEARCH

    loop bounded GPU sub-batches
        C->>G: execute exact nonce subrange
        G-->>C: candidate count + candidate data

        alt candidate exists
            C->>O: complete 32-byte CPU oracle verification
            O-->>C: verified / mismatch
        end

        C->>C: check cancel/deadline/generation
    end

    C-->>E: RESULT(request_id, generations, status)

    E->>E: validate instance / request / generation / range

    alt candidate exists
        E->>P: canonical CPU hash for exact nonce
        P-->>E: complete digest + header
        E->>E: require exact equality
    end

    E-->>S: canonical result + diagnostics
    S->>S: final submission-eligibility check
```

### Cancellation and job-replacement sequence

```mermaid
sequenceDiagram
    participant S as Scheduler
    participant E as Engine parent
    participant C as CUDA child
    participant G as GPU

    S->>E: new job generation N+1
    E->>C: CANCEL(request R, superseded)

    Note over C,G: currently launched bounded batch may finish

    G-->>C: current sub-batch completes
    C->>C: observe cancel; discard unpublished old-job candidate
    C-->>E: CANCELLED(R, processed_count)

    E->>C: LOAD_JOB(generation N+1)
    C->>G: build matrix only if canonical matrix key changed
    C-->>E: JOB_READY(N+1)

    E-->>S: ready for new nonce reservation
```

### Versioned IPC message schema

Every frame carries protocol version, request ID, session generation and job generation in its envelope. Messages not attached to a search use request ID zero.

| Message | Direction | Required payload | Terminal? |
|---|---|---|---|
| `HELLO` | Parent→child | supported protocol range, parent build SHA, expected Core/engine identity, device selector, max-frame capability | No |
| `READY` | Child→parent | negotiated version, engine instance ID, child build SHA, CUDA versions, physical device identity, feature bits | No |
| `LOAD_JOB` | Parent→child | immutable header80, target32, matrix key, algorithm ID | No |
| `JOB_READY` | Child→parent | generation, matrix key, cache hit/miss, preparation timing | No |
| `SEARCH` | Parent→child | nonce start/count, batch size, deadline representation | No |
| `CANCEL` | Parent→child | request ID, reason, superseding generation if applicable | No |
| `RESULT` | Child→parent | status, processed count, next nonce, bounded candidates, timings, cache evidence | Yes |
| `ERROR` | Either | error class/code, recoverability, bounded context | Depends |
| `PING` | Parent→child | sequence, parent monotonic timestamp | No |
| `PONG` | Child→parent | state, active request, last completed batch timestamp | No |
| `SHUTDOWN` | Parent→child | reason, graceful mode | No |
| `BYE` | Child→parent | final cleanup state | Engine terminal |

Protocol-major mismatch is fatal. Minor revisions may add optional ignorable fields only when explicitly negotiated. Unknown mandatory message types, duplicate terminal results, unknown request IDs, generation regression, malformed JSON, invalid UTF-8, oversized frames and out-of-range candidate data are protocol errors.

Example:

```json
{
  "status": "found",
  "engine_instance_id": "8b90c7f6...",
  "processed_count": 128,
  "next_nonce": 123456896,
  "candidate": {
    "nonce": 123456811,
    "digest_hex": "64-hex-characters"
  },
  "matrix": {
    "key": "hex",
    "cache_hit": true
  },
  "timing_us": {
    "queue": 0,
    "job_prepare": 0,
    "gpu_kernel": 0,
    "host_to_device": 0,
    "device_to_host": 0,
    "helper_cpu_recheck": 0
  }
}
```

The timing values above are **schema examples only**, not measurements.

### Error taxonomy

| Class | Examples | Default parent action |
|---|---|---|
| `REQUEST_INVALID` | zero count, range wrap, unsupported batch, wrong generation | Reject request; helper may remain alive |
| `PROTOCOL_VIOLATION` | bad magic/version/length, malformed frame, duplicate terminal response | Kill and recreate helper |
| `DEVICE_IDENTITY_MISMATCH` | restarted helper binds a different GPU | Fail closed |
| `CUDA_INIT_FAILURE` | no device, initialization/driver/runtime failure | Bounded restart then fallback |
| `CUDA_RUNTIME_FAILURE` | allocation, launch, copy or synchronization error | Mark request lost; recreate helper |
| `CANDIDATE_CONTRACT_FAILURE` | nonce out of range, duplicate candidate, malformed digest | Never submit; recreate/quarantine |
| `GPU_CPU_DIGEST_MISMATCH` | helper or parent full-digest mismatch | Never submit; disable/quarantine persistent path |
| `CPU_TARGET_REJECT` | CPU canonical digest fails requested target | Never submit; correctness incident |
| `CANCELLED` | superseded job or explicit stop | Normal terminal condition |
| `TIMEOUT` | deadline exceeded | Cancel then force-kill if required |
| `ENGINE_LOST` | EOF, crash, forced termination | Consume ambiguous nonce range; restart/fallback |
| `RESOURCE_EXHAUSTED` | bounded allocation or queue failure | No unbounded retry |
| `SHUTDOWN_FAILURE` | grace exceeded | Force-kill contained tree |

All diagnostic messages must be bounded and escaped. Raw helper output must not be trusted as already-sanitized application JSON.

### Migration plan

**Instrumentation completion.** Before changing lifetime, add explicit measurements around CUDA discovery/device selection, allocations, event/stream setup, buffer release, helper result serialization and total helper wall time. This closes the largest current evidence gap.

**Engine abstraction.** Introduce `ICudaEngine` and make the existing one-shot path an implementation of that interface. Do not alter process semantics or kernel behavior in this step.

**Shared CPU trust boundary.** Move mandatory parent candidate recheck into a backend-independent helper so no CUDA engine implementation can accidentally bypass it.

**Fake persistent protocol.** Implement framing, state machine and fake child without CUDA. Exercise fragmented reads/writes, malformed frames, overflow, backpressure, heartbeats, process loss, generation mismatch and cancellation on Windows and Linux.

**Persistent CUDA correctness mode.** Add persistent child mode while preserving one active SEARCH per GPU, current synchronous CUDA semantics, helper-side Core oracle and parent CPU recheck. Reuse only buffer/event/process state first.

**Matrix cache.** Enable matrix reuse only after deterministic canonical-key tests. Initially, rebuilding the matrix on each `LOAD_JOB` is acceptable if it reduces migration risk.

**Physical A/B.** Compare one-shot and persistent modes on the same Windows 11 RTX 3060 with replayed immutable jobs and identical software/hardware conditions.

**Opt-in product path.** Persistent mode becomes experimentally selectable only if all correctness, containment, recovery and A/B criteria pass.

**Optional optimization stage.** Pinned memory, async copies, multi-stream execution and CUDA Graphs come after the lifetime architecture is established and profiled.

## Validation, acceptance, rollback and backlog

### Existing verified experimental evidence

CUDA PR #37 reports complete GPU/CPU digest parity work using a 10,000-case corpus and fixed vectors on physical Windows 11 RTX 3060 hardware. Its PR description identifies the exact validation head, strict CUDA FP flags and physical Release/Debug runs.  ([R18](https://github.com/edisontw/pepepow-miner/pull/37))

CUDA PR #38 records bounded-search validation on the RTX 3060 and explicitly describes one immutable job context with a nonce-independent 32 KiB matrix reused across bounded batches, GPU full-digest target comparison and synchronous pinned-Core/OpenLibm CPU rechecking of every candidate. It also records a delayed-oracle timeout fixture in which no candidates were published after the deadline.  ([R7](https://github.com/edisontw/pepepow-miner/pull/38))

Current PR #61 records Windows 11 native and WSL Ubuntu 24.04 `36/36` CTest passes, an earlier physical RTX 3060 CUDA run, bounded RTX 3060 search/device-smoke validation including full CPU digest recheck, and explicitly no Linux CUDA acceptance. It also states that the local profiling evidence does not explain the historical continuous-pool rejection/throughput evidence.  ([R17](https://github.com/edisontw/pepepow-miner/pull/61))

These are **VERIFIED EXPERIMENT** records from the repository, not new experiments performed during this research run. None constitutes G4 acceptance.

### Mock and deterministic test matrix

| Test | One-shot baseline | Persistent fake child | Persistent real helper / no-GPU where possible | Required result |
|---|:---:|:---:|:---:|---|
| Protocol-major mismatch | N/A | ✓ | ✓ | Fail closed before work |
| Oversized frame | N/A | ✓ | ✓ | Reject before payload allocation |
| Truncated envelope/payload | N/A | ✓ | ✓ | Detect EOF/protocol violation |
| Partial read/write fragmentation | N/A | ✓ | ✓ | Correct reassembly |
| Invalid UTF-8 / JSON | N/A | ✓ | ✓ | Bounded protocol failure |
| Unknown message type | N/A | ✓ | ✓ | Reject under negotiated rules |
| Duplicate request ID | N/A | ✓ | ✓ | No duplicate execution |
| Duplicate terminal result | N/A | ✓ | ✓ | Fatal protocol violation |
| Session generation mismatch | Existing controller coverage | ✓ | ✓ | Never reaches submit path |
| Job generation mismatch | Existing stale coverage | ✓ | ✓ | Reject old result |
| Same pool job ID, changed seed-header | Existing job coverage | ✓ | ✓ | Matrix key must change |
| Different pool job ID, identical seed-header | N/A | ✓ | ✓ | Canonical matrix key may match |
| Nonce range starting at zero | ✓ | ✓ | ✓ | Exact coverage |
| Range ending at `UINT32_MAX` | ✓ | ✓ | ✓ | No wrap |
| Range that would wrap | ✓ | ✓ | ✓ | Reject before execution |
| Cancel before SEARCH | ✓ | ✓ | ✓ | No GPU work |
| Cancel during bounded batch | ✓ | ✓ | Physical device | No candidate published after cancel boundary |
| New generation while result is in flight | Existing stale tests | ✓ | ✓ | Parent generation fence rejects |
| Deadline during helper CPU recheck | Existing PR #38 evidence | ✓ | Physical device | No late candidate publication |
| Child clean exit while idle | N/A | ✓ | ✓ | Restart/fallback |
| Child crash during request | Existing process concepts | ✓ | ✓ | In-flight range not blindly reused |
| Child ignores cancel | Existing force-kill baseline | ✓ | ✓ | Bounded force termination |
| Descendant survives helper leader | Existing Linux pattern | ✓ | ✓ | Process-group cleanup |
| Abrupt parent death Linux | N/A | Integration | Integration | PDEATHSIG leaves no helper |
| Windows Job handle closure | Current semantic baseline | Integration | Integration | Tree terminates |
| Wrong device UUID after restart | N/A | ✓ | Physical device | Fail closed |
| Corrupt GPU digest | Existing test | ✓ | ✓ | Parent CPU recheck rejects |
| Corrupt candidate header | Parent invariant | ✓ | ✓ | Parent CPU recheck rejects |
| Candidate outside request | Existing decoder | ✓ | ✓ | Reject |
| Candidate count exceeds bound | Existing decoder | ✓ | ✓ | Bounded rejection |
| 1,000 fake start/stop cycles | N/A | ✓ | N/A | No handle/FD growth |
| Repeated job reload | N/A | ✓ | N/A | No queue/state growth |
| Restart-budget exhaustion | N/A | ✓ | ✓ | Deterministic one-shot fallback |

The current decoder already implements a 1 MiB result limit, a candidate-count limit of 256 and range validation, providing useful contracts that the new protocol should preserve.  ([R4](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_result_decoder.hpp), [R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp))

### Physical RTX 3060 test matrix

All physical comparisons should use the **same commit, Release build, CUDA toolkit/driver, Windows power plan, GPU power/clock settings, replayed jobs, batch configuration and thermal starting condition**. A live pool stream should not be the primary persistent-vs-one-shot benchmark because varying job/network behavior would confound engine overhead.

| Experiment | One-shot | Persistent | Primary measurements |
|---|:---:|:---:|---|
| Cold first request | ✓ | ✓ | OS process start, CUDA discovery/init, allocation, job prep, total wall |
| Warm repeated same-matrix requests | ✓ | ✓ | Request wall, matrix builds/hits, active search H/s |
| Warm repeated changed-matrix requests | ✓ | ✓ | Job preparation/transition |
| Batch 128 / 256 controlled sweep | ✓ | ✓ | Kernel, wall, cancellation latency |
| Rapid job-replacement replay | ✓ | ✓ | Transition latency, stale suppression, wasted work |
| Randomized cancellation phase | ✓ | ✓ | p50/p95/p99 cancel-to-terminal |
| Deterministic candidate target | ✓ | ✓ | Helper recheck, parent recheck and exact parity |
| Forced helper crash | ✓ | ✓ | Cleanup, restart, fallback |
| Protocol corruption | N/A | ✓ | Fail-closed recovery |
| One-hour resource soak | ✓ | ✓ | VRAM, RSS, handles/FDs, restart count |
| Longer project-gate soak | Existing gate policy | Experimental | No gate change from Research 04 |
| Device reorder/restart where safely reproducible | N/A | ✓ | UUID/PCI binding |

No preselected speedup percentage should be treated as an acceptance requirement. The current evidence does not establish the magnitude of setup overhead. Adoption should instead require correctness non-regression plus a reproducible operational benefit under a product-relevant workload without material regression in stop/job-transition latency.

### Instrumentation required before judging persistence

```text
parent:
  request_wall_us
  process_create_assign_resume_us
  protocol_write_us
  protocol_queue_wait_us
  response_wait_us
  protocol_read_decode_us
  parent_cpu_recheck_us

child startup:
  cuda_discovery_us
  cuda_set_device_us
  cuda_buffer_allocate_us
  cuda_event_stream_create_us
  child_ready_total_us

per job:
  h2d_job_us
  matrix_seed_and_build_us
  job_ready_total_us
  matrix_cache_hit

per search:
  gpu_event_interval_us
  d2h_candidate_us
  helper_cpu_recheck_us
  host_batch_loop_other_us
  search_total_us

shutdown:
  cuda_resource_release_us
  graceful_shutdown_us
  forced_kill_boolean
```

Every timing field must declare whether it is **host wall-clock**, **CUDA-event time**, or a **nested aggregate**. Include engine mode, engine instance ID, session generation, job generation, request ID, requested/processed hash count, batch size and matrix cache hit/miss in the profiling record.

This prevents the exact ambiguity present in the current timing hierarchy, where child-wall and helper-internal fields overlap.

### Acceptance criteria

| Area | Acceptance criterion |
|---|---|
| Consensus correctness | Every GPU candidate reaching the parent is recomputed by the pinned canonical CPU path; complete 32-byte digest and header must match before return/submission |
| Differential corpus | Existing complete CUDA digest corpus and bounded-search correctness tests remain passing at exact persistent-engine head |
| Range correctness | No overlap/wrap in parent-reserved nonce ranges; crash recovery never silently reissues ambiguous in-flight work |
| Generation safety | Zero old-generation results reach submission in deterministic replacement/reconnect fixtures |
| Cancellation safety | No candidate from cancelled/superseded request is published after its terminal cancellation boundary |
| Protocol boundedness | Oversized, malformed, truncated and adversarial frames fail closed without unbounded allocation/queue growth |
| Windows containment | Job Object tests leave no child/descendant after forced parent or engine termination |
| Linux containment | Process-group + PDEATHSIG tests leave no helper after explicit termination or abrupt parent death |
| Device binding | Startup/restart verifies stable physical identity and fails closed on unexpected GPU |
| Resource stability | Repeated load/search/cancel/restart shows no monotonic helper-attributable handle, FD, VRAM or RSS leak |
| Recovery | Crash/hang triggers bounded restart and deterministic one-shot/CPU fallback without miner-wide failure |
| Observability | Cold/warm startup, allocation, matrix, kernel, transfer, recheck and total request timings have unambiguous nesting semantics |
| Performance evidence | Owner RTX 3060 same-workload A/B demonstrates reproducible value; no unmeasured speed claim is accepted |
| Stop/job-transition behavior | Persistent mode does not materially regress bounded stop or stale-work behavior versus one-shot |
| Packaging | Persistent helper and fallback pass relocated Owner-bundle tests; no public distribution claim follows automatically |
| Project gates | G0/G1–G5 and Distribution License Compliance remain unchanged unless separately accepted |

A reproducible failure of full CPU parity, device binding, containment, generation fencing or cancellation publication safety blocks persistent-engine advancement regardless of performance.

### Rollback strategy

The rollback mechanism should be maintained as an architectural capability rather than relying only on source-control reversion.

1. `OneShotCudaEngine` remains built and exercised continuously.
2. Persistent mode remains controlled by an experimental engine-selection setting until independently accepted.
3. Handshake/device-validation failure falls back before work reservation where possible.
4. Failure after reservation causes the ambiguous in-flight range to be consumed and the next engine to receive a fresh range.
5. Any GPU/CPU digest mismatch disables/quarantines the persistent CUDA path for the session and retains diagnostic evidence rather than automatically trusting a retry.
6. A runtime kill switch disables persistent execution without disabling the established one-shot CUDA path.
7. Parent/helper protocol-version mismatch fails closed.
8. File-based one-shot process tests remain until persistent mode has independent long-duration hardware evidence and Owner approval.

### Prioritized development backlog

| Priority | Work item | Rationale | Required evidence |
|---|---|---|---|
| P0 | Add missing CUDA discovery/init/allocation/free timing | Current timing cannot isolate reusable setup | Deterministic timing tests + RTX 3060 trace |
| P0 | Extract `ICudaEngine` and wrap one-shot unchanged | Enables safe migration/fallback | Existing regression suite |
| P0 | Centralize mandatory parent full-digest/header recheck | Makes invariant backend-independent | Corrupt digest/header negative tests |
| P0 | Implement bounded framed protocol + fake child | Exercises highest-risk state logic without CUDA | Win/Linux protocol suite |
| P0 | Reuse Windows Job Object secure-launch pattern with pipe handles | Preserve containment | Forced tree-kill integration |
| P0 | Add race-safe Linux `PR_SET_PDEATHSIG` while retaining process groups | Close abrupt-parent-death gap | Parent-death integration |
| P0 | Add engine/session/job/request identity fences | Prevent delayed-result confusion | Rapid replacement fixtures |
| P0 | Formalize parent-owned nonce reservation/crash semantics | Avoid ambiguous duplicate work | Crash-at-state tests |
| P1 | Persistent helper with reusable allocations/events | Core lifetime experiment | Offline parity + physical GPU |
| P1 | Canonical single-entry matrix cache | Reuse known job-invariant state | Cache identity fixtures + GPU timing |
| P1 | Bounded restart policy + automatic one-shot fallback | Operational safety | Injected crash/hang tests |
| P1 | Independent heartbeat/control thread | Detect stuck helper | Hung-worker fixtures |
| P1 | Same-replay RTX 3060 A/B harness | Decide whether persistence is worthwhile | Controlled raw measurements |
| P2 | Pinned memory / async-copy experiment | Only if transfers are material | Timing + system-impact evidence |
| P2 | Non-default stream experiment | Only if dependency graph permits useful overlap | Profiler + parity evidence |
| P2 | CUDA Graph experiment | Only if repeated launch overhead is material | Launch profile + cancellation/parity |
| P3 | Shared-memory IPC | No current payload-volume justification | Demonstrated pipe bottleneck |
| P3 | Socket/named-pipe daemon mode | No current multi-client requirement | Product requirement |
| P3 | Remove helper-side CPU oracle subprocess | Correctness-sensitive and low urgency | Separate ADR/full differential tests |
| Not recommended now | Make in-process CUDA the default | Removes proven fault-isolation boundary without evidence | Separate architecture decision |

## Open questions and traceable references

### Open questions

**UNKNOWN / REQUIRES TESTING — How much of `cuda_child_wait_us` is reusable setup?** Current helper timing does not independently isolate CUDA runtime discovery/initialization, `cudaSetDevice`, allocations, event creation, release or result serialization. This is the first measurement gap to close.  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu), [R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp))

**UNKNOWN / REQUIRES TESTING — Does persistence materially improve whole-session throughput on the RTX 3060?** Current evidence cannot answer this because historical live-pool and later localhost measurements used different conditions, and PR #61 itself says the new localhost profiles do not explain the historical live-pool gap.  ([R5](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/docs/DEVELOPMENT_STATUS.md), [R17](https://github.com/edisontw/pepepow-miner/pull/61))

**UNKNOWN / REQUIRES TESTING — What bounded batch size best balances throughput, job replacement and stop latency?** The current parent defaults to 128 and caps its configured batch size at 256, but persistence may alter the optimal balance by removing repeated process setup.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp))

**UNKNOWN / REQUIRES TESTING — Should the helper-side CPU oracle remain once the persistent path is mature?** It provides defense in depth but can launch an additional process whenever candidates require recheck. The parent check remains mandatory regardless.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu), [R18](https://github.com/edisontw/pepepow-miner/pull/37))

**UNKNOWN / REQUIRES TESTING — Should target-only updates with the same canonical matrix key avoid matrix rebuild?** The current algorithm structure makes matrix identity independent of the nonce and target, but scheduler semantics and immutable-job handling must be validated before exploiting this across job transitions.  ([R13](https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/01_CORE_TECHNICAL_RESEARCH.en.md), [R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

**UNKNOWN / REQUIRES TESTING — What heartbeat and restart thresholds are appropriate?** They should be derived from measured batch/control latency rather than arbitrary constants.

**UNKNOWN / REQUIRES TESTING — Bare-metal Linux CUDA persistent behavior.** PR #61 explicitly says WSL exposed the RTX 3060 through `nvidia-smi` but lacked `nvcc`, and no Linux CUDA kernel/device acceptance is claimed.  ([R17](https://github.com/edisontw/pepepow-miner/pull/61))

### Traceable references

**[R1] PEPEPOW Miner main commit examined**  
`edisontw/pepepow-miner@3f0b6b1a3f141328694b0fad19ce9cfcb921130d`  
`https://github.com/edisontw/pepepow-miner/commit/3f0b6b1a3f141328694b0fad19ce9cfcb921130d`  ([R1](https://github.com/edisontw/pepepow-miner/commit/3f0b6b1a3f141328694b0fad19ce9cfcb921130d))

**[R2] CUDA parent process wrapper at PR #61 HEAD**  
`include/pepepow/cuda_search_process.hpp` at `5ec451290fb8f48c896108a39a879acc47201d74`  
`https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp`  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R18](https://github.com/edisontw/pepepow-miner/pull/37))

**[R3] CUDA HooHash bounded-search helper at PR #61 HEAD**  
`tools/gpu/cuda_hoohash_digest_stage.cu` at `5ec451290fb8f48c896108a39a879acc47201d74`  
`https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu`  ([R3](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/tools/gpu/cuda_hoohash_digest_stage.cu))

**[R4] CUDA result decoder/timing schema at PR #61 HEAD**  
`include/pepepow/cuda_search_result_decoder.hpp` at `5ec451290fb8f48c896108a39a879acc47201d74`  
`https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_result_decoder.hpp`  ([R4](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_result_decoder.hpp))

**[R5] Current development status at PR #61 HEAD**  
`docs/DEVELOPMENT_STATUS.md` at `5ec451290fb8f48c896108a39a879acc47201d74`  
`https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/docs/DEVELOPMENT_STATUS.md`  ([R5](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/docs/DEVELOPMENT_STATUS.md))

**[R6] Phase II Deep Technical Research brief supplied for this run**  
Attached file: `貼上的文字 (1).txt`, research snapshot dated 2026-11-30. [source gap: the Owner-supplied research brief is not included in this repository]

**[R7] CUDA bounded-search PR #38**  
Exact validation head reported by the PR: `def3c24c1834eef848e73f03f922d8fada1edfb5`  
`https://github.com/edisontw/pepepow-miner/pull/38`  ([R7](https://github.com/edisontw/pepepow-miner/pull/38))

**[R8] Microsoft — Job Objects**  
`https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects`  ([R8](https://learn.microsoft.com/en-us/windows/win32/procthread/job-objects))

**[R9] Microsoft — `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`**  
`https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_basic_limit_information`  ([R9](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_basic_limit_information))

**[R10] Linux man-pages — `PR_SET_PDEATHSIG`**  
`https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html`  ([R10](https://man7.org/linux/man-pages/man2/PR_SET_PDEATHSIG.2const.html))

**[R11] NVIDIA — CUDA C++ Best Practices Guide**  
Pinned memory and asynchronous/overlapping host-device transfers.  
`https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/`  ([R11](https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/))

**[R12] NVIDIA — CUDA Programming Guide, CUDA Graphs**  
`https://docs.nvidia.com/cuda/cuda-programming-guide/04-special-topics/cuda-graphs.html`  ([R12](https://docs.nvidia.com/cuda/cuda-programming-guide/04-special-topics/cuda-graphs.html))

**[R13] Existing research 01 — Core Technical Research**  
`docs/research/01_CORE_TECHNICAL_RESEARCH.en.md` at main `3f0b6b1a3f141328694b0fad19ce9cfcb921130d`  
`https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/01_CORE_TECHNICAL_RESEARCH.en.md`  ([R13](https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/01_CORE_TECHNICAL_RESEARCH.en.md))

**[R14] Existing research 02 — Architecture and Performance**  
`docs/research/02_ARCHITECTURE_PERFORMANCE.en.md` at main `3f0b6b1a3f141328694b0fad19ce9cfcb921130d`  
`https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/02_ARCHITECTURE_PERFORMANCE.en.md`  ([R14](https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/02_ARCHITECTURE_PERFORMANCE.en.md))

**[R15] Existing research 03 — Product Development Plan**  
`docs/research/03_PRODUCT_DEVELOPMENT_PLAN.en.md` at main `3f0b6b1a3f141328694b0fad19ce9cfcb921130d`  
`https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/03_PRODUCT_DEVELOPMENT_PLAN.en.md`  ([R15](https://raw.githubusercontent.com/edisontw/pepepow-miner/3f0b6b1a3f141328694b0fad19ce9cfcb921130d/docs/research/03_PRODUCT_DEVELOPMENT_PLAN.en.md))

**[R16] NVIDIA — `cudaDeviceProp` / UUID and PCI device identity**  
`https://docs.nvidia.com/cuda/cuda-runtime-api/cuda_runtime_api/structcudaDeviceProp.html`  ([R16](https://docs.nvidia.com/cuda/cuda-runtime-api/cuda_runtime_api/structcudaDeviceProp.html))

**[R17] Desktop Alpha v0.1.3 PR #61**  
Reviewed HEAD: `5ec451290fb8f48c896108a39a879acc47201d74`  
`https://github.com/edisontw/pepepow-miner/pull/61`  ([R17](https://github.com/edisontw/pepepow-miner/pull/61))

**[R18] CUDA full-digest parity PR #37**  
Exact validation head reported in the PR: `38873a5606f9cf722c28e5871ab1659521f48cba`  
`https://github.com/edisontw/pepepow-miner/pull/37`  ([R18](https://github.com/edisontw/pepepow-miner/pull/37))

### Final engineering disposition

**PROPOSED DESIGN:** proceed with a persistent **isolated CUDA subprocess** experiment rather than an in-process CUDA rewrite. First complete timing instrumentation, then extract `ICudaEngine`, establish bounded fake-protocol/state-machine tests, retain the one-shot baseline, harden Linux parent-death behavior, and only then enable persistent CUDA resource reuse.

**Invariant:** no architectural optimization may weaken complete 32-byte CPU candidate recomputation, generation/submission-eligibility checks, bounded cancellation, process-tree containment, or the ability to fall back to the one-shot path. The current parent-side source already enforces complete digest/header equality before returning a CUDA candidate, and this must remain the trust boundary.  ([R2](https://raw.githubusercontent.com/edisontw/pepepow-miner/5ec451290fb8f48c896108a39a879acc47201d74/include/pepepow/cuda_search_process.hpp), [R18](https://github.com/edisontw/pepepow-miner/pull/37))

**Performance conclusion: UNKNOWN / REQUIRES TESTING.** The inspected source proves that process lifetime, CUDA allocations/events and matrix preparation are recreated across one-shot helper invocations and therefore are technically reusable. It does **not** prove that these costs dominate the current RTX 3060 workload, nor that they explain historical live-pool throughput. Persistent execution should be adopted only after controlled same-workload physical A/B evidence demonstrates value without correctness, cancellation, lifecycle or stale-work regression.