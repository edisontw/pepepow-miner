# GPU throughput stage 4 bottleneck analysis

## Scope

This CPU-only analysis uses the eight original stage 3 localhost profiles. The
[profile summary](gpu-throughput-stage4-profile-20261223.json) was reproduced from
profile hashes and the original binary, fixture, profiler and schedule identities.
Values below are medians of two per-run medians for each mode and variant. The
corrected Windows candidate passed its contracts. These measurements describe
the original binaries and returned no candidates. The later corrected-binary
session comparison is recorded in the
[corrected-helper follow-up](gpu-throughput-corrected-followup-20261223.md).

## Ranked observations

| Priority | Observation | Evidence |
| --- | --- | --- |
| 1 | GPU search kernel | 99.3–104.5 ms per batch across the four groups. This is the largest measured steady-state interval. |
| 2 | One-shot process lifecycle | Backend wall time was 258–265 ms one-shot and 118–130 ms persistent. Child process wall time was about 249–251 ms one-shot and 113–115 ms persistent. These intervals include other work. |
| 3 | Persistent startup | Context initialization was 68–71 ms and device discovery 25–29 ms in the sampled startup records. These are startup observations. |
| 4 | Candidate recheck | The corrected persistent KAT spent 23.9–30.8 ms in CPU recheck on its first three requests. The ordinary profiles returned no candidates. |
| 5 | Header transfer and job preparation | Host-to-device medians were 0.09–0.28 ms and job preparation 0.016–0.017 ms in these fixed-job profiles. Cache misses and changed jobs need separate consideration. |

Device-to-host wall waits were about 99–104 ms and overlap the GPU kernel.
Backend, child, kernel, transfer and socket-poll intervals overlap. Summing them
would double-count work. The reported medians cannot establish exclusive costs.

## Decision

The existing exact LUT remains the isolated candidate. The corrected-helper
session comparison is complete and showed no consistent whole-session gain.
Prioritize measuring kernel occupancy, stalls and memory behavior before
selecting a further kernel change. The R08 theoretical occupancy and compiler
resource counts do not measure achieved occupancy. No energy, cache or stall
counters were collected in the original analysis. Stage 4 hardware profiling
remains pending. The strict default and formal gates remain unchanged.

## Compiler resource report

An offline Release build for `sm_86` with CUDA 13.3.73 and MSVC 19.44.35230
used `-DCMAKE_CUDA_FLAGS=-Xptxas=-v` to collect compiler output. The
[resource report](gpu-throughput-stage4-resources-20261223.json) identifies the
source, build cache, binaries and full log. The [curated compiler output](gpu-throughput-stage4-ptxas-20261223.txt)
preserves the target-specific resource lines. The build ran no GPU workload.
These are separately compiled resource-report binaries.

| Kernel | Strict registers | LUT registers | Stack frame | Spill stores / loads |
| --- | --- | --- | --- | --- |
| Digest | 80 | 80 | 688 bytes | 0 / 0 bytes |
| Prepare inputs | 72 | 72 | 64 bytes | 0 / 0 bytes |
| Generate matrix | 38 | 38 | 0 bytes | 0 / 0 bytes |
| Collect candidates | 22 | 22 | 0 bytes | 0 / 0 bytes |
| Generate lookup | — | 14 | 0 bytes | 0 / 0 bytes |

The lookup adds a 512 KiB device buffer and runs on a matrix cache miss.
Compiler stack and spill counts do not establish actual occupancy, cache hit
rates or memory stalls. No further kernel variant is selected until those
measurements support a specific change.

## Binary comparison

The original and corrected strict helpers have byte-identical `.nv_fatb`
sections. The same holds for the original and corrected LUT helpers. The
[strict comparison](gpu-throughput-stage4-strict-fatbin-20261223.json) and
[LUT comparison](gpu-throughput-stage4-candidate-fatbin-20261223.json) record
the executable and embedded CUDA hashes. The Windows host code differs.
The original profiles returned no candidates, so the corrected Oracle launch
path was not exercised in those profiles. This supports reuse of the kernel
measurements. Corrected-binary whole-session performance is recorded in the
[corrected-helper follow-up](gpu-throughput-corrected-followup-20261223.md).
`tools/research/gpu_throughput_binary_identity.py` reproduces the comparison.

The CPU-only analyzer is `tools/research/gpu_throughput_analyze.py`. Supply the
original `stage3-supervised` profile directory and the stage 3 summary and
manifest. The output path must be new. The analyzer rejects changed receipts,
binary identities and schedules. Its tests cover missing and altered profiles.
The compiler report can be extracted with `tools/research/gpu_throughput_resources.py`.
Use `--help` for the required log, source, cache, binary and output paths.

## 2026-12-24 profiler availability checkpoint

The read-only preflight sampled the RTX 3060 five times at roughly one-second
intervals. GPU utilization was 2% in each sample, and the same 14 compute-client
PIDs appeared in all five. Compared with the latest saved 15-client baseline,
the current set was a subset: PID 6740 had exited and no new PID appeared.
The GPU identity was `<redacted-gpu-uuid>`, driver
610.88, compute capability 8.6. These samples only describe the observation
window and do not identify the owners of background clients.

Nsight Compute (`ncu`) and Nsight Systems (`nsys`) were not found on PATH. No
`ncu.exe` was present in CUDA 13.3's `bin` directory or the existing Strata
CUDA application path. The NVIDIA Corporation top-level directory listing
contained no Nsight Compute installation directory.
`nvprof` was also unavailable. The installed tools therefore cannot collect
the requested achieved-occupancy, cache or stall counters. `nvidia-smi`
utilization samples are not a substitute for those per-kernel metrics.

No GPU workload was launched during this checkpoint. The existing compiler
resource report remains valid but does not answer the hardware-counter
questions, and no additional kernel candidate was selected. The later
[profiler readiness record](gpu-throughput-stage4-20261224.md) covers the
downloaded tools, static analysis and counter permission error.
