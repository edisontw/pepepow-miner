# GPU throughput stage 7 local decision and rollback

## Decision

**NO-GO for promotion.** Retain the strict implementation as the default.
The exact FP64 lookup and zero-skip helper remains an opt-in research
candidate. It completed two short reversed session pairs per mode. Whole-session
gains were 1.24% median one-shot and −0.13% median persistent. Broader
performance evidence and hardware profiling remain open. Q28 stays
research-only, and Q22 and Q24 remain unselected. Formal gates and the
distribution HOLD are unchanged.

| Evidence | Result |
| --- | --- |
| [Stage 2](gpu-throughput-stage2-20261223.md) | 1,000,000 complete digests matched. Eight pairs gave a 4.666% median pipeline gain, with seven positive pairs. |
| [Stage 3](gpu-throughput-stage3-20261223.md) | The corrected helper completed two session pairs per mode. All pairs stayed within the 2% regression limit. The measured persistent session gain was slightly negative. |
| [Stage 4](gpu-throughput-stage4-20261223.md) | Digest work was the largest measured steady-state interval. The compiler reported 80 registers and 688 stack bytes per thread for both digest kernels. Achieved occupancy, stalls, cache behavior and energy remain unknown. The lookup adds 512 KiB alongside the 32 KiB matrix. |
| [Stage 5](gpu-throughput-stage5-20261223.md) | The CPU Q28 certificate matched the frozen million and 2,191 holdout cases with strict fallback. GPU term equivalence and fallback cost remain unverified. |
| [Stage 6](gpu-throughput-stage6-20261223.md) | Raw Q22 and Q24 failed full-digest and target-recall checks. The guarded cost is unmeasured. |

## Artifacts

The corrected strict helper and candidate were identified by SHA-256.
The following paths are relative to `build/gpu-throughput-20261223`.

| Artifact | SHA-256 |
| --- | --- |
| `cuda-contract-msvc/pepepow-cuda-hoohash-search.exe` | `68ab2422a65e42b3e4b358a54ba8f1760054d79f2264c361a538d25aed087b5e` |
| `cuda-contract-msvc/pepepow-cuda-hoohash-search-exact-lut.exe` | `6b6c4837d9762a24bf71155cd71539963697b90ca94c71b4b85c4c4e9d49dd63` |

The [stage 3 fixed manifest](gpu-throughput-stage3-fixed-manifest-20261223.json)
identifies the corrected candidate and the original strict helper used in the
contract setup. The [strict](gpu-throughput-stage4-strict-fatbin-20261223.json)
and [candidate](gpu-throughput-stage4-candidate-fatbin-20261223.json) binary
comparisons establish identical embedded device code across each original and
corrected helper. Host code differs. The separate stage 4 resource-build
identities are in the [resource report](gpu-throughput-stage4-resources-20261223.json).
The [stage 5 manifest](gpu-throughput-stage5-manifest-20261223.json) and
verified source snapshot under `build/gpu-throughput-20261223/stage5-source-snapshot`
identify the CPU probe and its dependencies.

## Rollback procedure

1. Stop the current mining session through its normal stop control and wait
   for its child to exit.
2. Verify the strict helper's SHA-256 against the table. Preserve the existing
   CPU oracle, device mode, batch size, resource limits and pool configuration.
3. For a separately authorized new session, set `--cuda-engine` to the strict
   helper path. Leave the experimental helper unselected. The CLI takes the
   helper path explicitly and defaults to one-shot mode.
4. Confirm the selected helper and normal shutdown in the session evidence.
   A live restart or GPU validation requires its own authorization.

The [selection dry run](gpu-throughput-stage7-selection-20261223.json) exercised
strict, candidate and strict selection in fresh Windows miner processes for
both one-shot and persistent modes. It used CPU-only child stubs and a
localhost Stratum fixture. All six launches selected the expected stub and
none required forced termination. The stubs deliberately exited with code
86, so miner exit codes reflect the injected failure and stop request.
The dry run verifies selection wiring and helper identities. It does not
exercise a live GPU rollback or a running-session switch.

Reproduce the selection dry run with the following PowerShell command and a
new output directory. The compiler directory must be on `PATH`.

~~~powershell
$b = 'build/gpu-throughput-20261223'
python -B tests/gpu_throughput_selection_dry_run.py `
  --miner "$b/miner-build/pepepow-live-miner.exe" `
  --oracle "$b/cuda-search-build/pepepow-hoohash-digest-core-oracle.exe" `
  --compiler D:/Dev/msys64/ucrt64/bin/gcc.exe `
  --strict-helper "$b/cuda-contract-msvc/pepepow-cuda-hoohash-search.exe" `
  --candidate-helper "$b/cuda-contract-msvc/pepepow-cuda-hoohash-search-exact-lut.exe" `
  --output-dir "$b/stage7-selection-new"
~~~

## Next decision

Hardware-counter profiling or any follow-on session tests need a separate
bounded GPU budget and a current background-client baseline. Preserve other
GPU workloads and existing power and clock settings. This local decision
grants no release, distribution or public-pool authorization.

The initial 2026-12-24 preflight found no Nsight Compute installation. The
later [Stage 4 readiness record](gpu-throughput-stage4-20261224.md) covers
the extracted tools, static comparison, counter permission error and proposed
run. No Stage 4 profiling workload has been launched.

The later static source attribution and both preflight stops are recorded in
the [Stage 4 readiness record](gpu-throughput-stage4-20261224.md). The
instruction counts do not establish runtime stalls or cache behavior.
Promotion remains NO-GO.

The [corrected-helper follow-up](gpu-throughput-followup-20261223.md)
stopped on a new external GPU client after one complete pair per mode.
The later run completed all eight profiles with a fresh background snapshot.
See the
[corrected-helper results](gpu-throughput-corrected-followup-20261223.md).
