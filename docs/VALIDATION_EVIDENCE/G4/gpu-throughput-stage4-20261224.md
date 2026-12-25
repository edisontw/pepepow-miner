# GPU throughput stage 4 profiler readiness

## Current result

The static instruction comparison is complete. Hardware counters remain
unmeasured. Nsight Compute reported ERR_NVGPUCTRPERM in both the workspace
and host execution environments. The host process had no administrator token.
No profiling workload was launched.

The [readiness record](gpu-throughput-stage4-profiler-readiness-20261224.json)
contains the query output, CLI identity and signature status. The CLI returned
exit code zero despite reporting the permission error, so the supervisor
checks the output as well.

## Tools

The NVIDIA Conda channel supplied these Windows packages. Their SHA-256
values were checked against the [NVIDIA channel index](https://conda.anaconda.org/nvidia/win-64/).

| Package | SHA-256 |
| --- | --- |
| Nsight Compute 2026.2.1.5 | 4eab2e47d9edb6e7ea087ba57d6e829062d8d0a7f3056fe11ec8657e2a0e2d03 |
| cuobjdump 13.3.29 | 1cc891172a12ddee8ab4ac9e5cb8ce647b7ca62fb136c93ba01f7f1fa8e6a9d7 |
| nvdisasm 13.3.29 | ca8dbb11d7af35deded75d42a0e3142d09fbb6a766e1f0c6fce4000a99a0b97d |

The packages and extracted files are under
D:\AI\Apps\nsight-compute-2026.2.1.5\ and
D:\AI\Apps\cuda-binary-utilities-13.3.29\. Their measured directory sizes
were 1,852,547,546 and 44,608,820 bytes respectively, including archives and
extraction files. No system installation, driver setting or persistent PATH
change was made.

## Static comparison

The [SASS report](gpu-throughput-stage4-sass-20261224.json) identifies the
corrected helpers and disassembly tools. It counts decoded instruction lines
in each sm_86 kernel. The digest kernel had the following counts.

| Static instruction lines | Strict | Exact LUT |
| --- | ---: | ---: |
| All | 6,336 | 6,344 |
| Local loads, LDL | 908 | 908 |
| Local stores, STL | 144 | 144 |
| Branches, BRA | 407 | 408 |

These counts include instructions on different control-flow paths. They
cannot establish dynamic execution counts, cache hit rates or stall time.
The earlier compiler report recorded zero spill loads and stores. The static
local-memory instructions alone do not establish register spilling.

An offline line information build reproduced every instruction encoding in
each digest kernel. The [source attribution report](gpu-throughput-stage4-source-lines-20261224.json)
records 6,336 matching encodings for strict and 6,344 for LUT. For both
variants, the compiler attributed 806 of 908 local loads and 112 of 144 local
stores to cuda_openlibm_trig_diagnostic.cuh. Line 98, in the argument
reduction loop, accounted for 470 local load instruction lines. These are
compiler source attributions. Inlining and control flow affect the mapping.
They identify code to investigate and provide no measurement of runtime cost.

The offline build used CUDA 13.3.1, MSVC 19.44, sm_86, line information,
disabled FMA and flush-to-zero, and precise division and square root.
The generated build command and disassembly files are in
build/gpu-throughput-20261224/stage4-lineinfo. The source attribution is
reproduced by tools/research/gpu_throughput_sass_lines.py.

## Proposed counter collection

The [revised proposal](gpu-throughput-stage4-profile-proposal-revised-20261224.json)
records five samples of the background clients and artifact hashes. It found
22 stable clients with utilization of 5%, 3%, 3%, 4% and 5%. Nine clients
were absent from the last run's recorded baseline. Earlier read-only
observations reached 31% and 28% utilization. The original
[proposal](gpu-throughput-stage4-profile-proposal-20261224.json) is retained
for history and has been superseded.

The proposed run uses one strict and one exact LUT invocation, each with
4,096 nonces. Nsight filters to one calculateDigests launch per variant
and may replay that launch to collect the requested sections. The maximum
budget is 150 seconds. The supervisor stops on a new outside GPU client,
idle utilization above 15%, a changed artifact, or the time limit. The 15%
limit preserves the last run's recorded 5% maximum plus 10 percentage
points. It compares the resulting digest files.

The non-administrator counter query was denied. A temporary Windows
administrator run may provide access. Running the proposal requires approval
for the new background clients and for the local Python supervisor, Nsight
and the two local helpers to run with that token. The supervisor stops if the
counter query still fails. Nsight is invoked with clock-control none and
cache-control none. The supervisor does not change driver permissions. No pool
is used. The supervisor was parsed and its preparation path executed. Its
privileged profiling path has not been run.

The Owner approved the revised proposal once. Its SHA-256 is
b729142d6bfc0df7deccee60a93c6e0e1332d738844cebf5390d734c4047bebd.
The final read-only preflight saw 21 clients, no new client and utilization
samples of 18%, 0%, 0%, 4% and 1%. The first sample exceeded the approved
15% limit. The [stop receipt](gpu-throughput-stage4-preflight-stopped-20261224.json)
records the result. No administrator prompt or GPU workload was started.

The supervisor now rejects the stopped plan. Its original source is preserved
under build/gpu-throughput-20261224/stage4-preflight-stopped. A further attempt
requires a fresh proposal and Owner approval.

## Retry proposal

The next read-only check saw 22 clients, including new PID 4, and utilization
of 2%, 1%, 1%, 0% and 3%. The process name was unavailable through
nvidia-smi. PID 21236 had exited since the revised proposal.
The [retry proposal](gpu-throughput-stage4-profile-proposal-retry-20261224.json)
records a fresh stable sample and retains the 15% idle limit and 150-second
budget. Its SHA-256 is
99e1f7facf5146ad4347fcd65456a7e195a563cf01b2be4a213ab56fafa90e6e.
The subsequent read-only check found 20 clients within the retry list and
utilization of 6%, 16%, 16%, 0% and 1%. The 16% samples exceeded the 15% limit.
The [retry stop receipt](gpu-throughput-stage4-preflight-retry-stopped-20261224.json)
blocks this proposal in the supervisor. Owner approval for PID 4 was still
pending. No workload or elevation was started.

## 2026-12-25 offline supervisor review

The supervisor now claims a plan with an exclusive file before starting the
counter query or workload. A claimed plan cannot be used again, including
after a failure. The identity check also covers the supervision modules and
the exact header bytes. The stopped proposal retains its original identities
and cannot be used with the updated supervisor.

This review made no GPU query and launched no workload. The privileged path
remains unverified. Any future proposal needs a new identity record and
Owner approval.

## Decision

Stage 4 remains open for actual occupancy, warp state and memory counters.
The strict implementation stays the default and the exact LUT stays opt-in.
The current static evidence does not justify selecting another kernel change.
