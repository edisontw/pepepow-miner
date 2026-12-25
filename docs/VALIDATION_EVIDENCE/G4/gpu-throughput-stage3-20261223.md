# GPU throughput stage 3 evidence

## Scope and outcome

The Owner approved at most three minutes of offline RTX 3060 work. Two reversed pairs compared strict and exact LUT helpers in one-shot and persistent modes, using six-second localhost profiles, 512-nonce ranges and batches of 128. The initial supervisor stopped after 83.20 seconds when the bounded candidate recheck failed. A 0.70-second retry failed identically. No public pool was contacted and no clocks or power settings were changed.

A CPU-only Windows probe reproduced child initialization failure with non-inheritable standard handles. The CUDA helper now opens inheritable NUL handles for the Oracle. The rebuilt candidate passed the live bounded and persistent contracts in 11.85 seconds. These covered full-digest candidate recheck, target boundaries, cache invalidation after changed work, cancellation, nonce boundaries and child cleanup. One persistent cancellation sample took 5.164 ms from frame write to terminal response. Physical device switching was not tested.

## Measurements

| Mode | Pair | Active gain | Whole-session gain |
| --- | --- | --- | --- |
| One-shot | 0 | 4.83% | -0.91% |
| One-shot | 1 | 4.41% | 1.27% |
| Persistent | 0 | 4.50% | 4.40% |
| Persistent | 1 | 4.68% | 5.93% |

These profiles used the original helper binaries. The fixed helper changes Windows Oracle process setup, and the profiles returned no candidates. The corrected-helper follow-up later completed two reversed pairs per mode. See the [corrected-helper session results](gpu-throughput-corrected-followup-20261223.md). Persistent profiles recorded one cache miss and 48 or 51 hits. Kernel event medians were approximately 99–105 ms. Device-to-host wall waits overlap kernel execution. No profile returned a candidate.

## Evidence and limits

The [summary](gpu-throughput-stage3-summary-20261223.json) records profile and contract evidence hashes. The [original manifest](gpu-throughput-stage3-manifest-20261223.json), [fixed manifest](gpu-throughput-stage3-fixed-manifest-20261223.json) and [persistent contract](gpu-throughput-stage3-persistent-20261223.json) record the tested identities and results. Raw profiles, logs and contracts remain under `build/gpu-throughput-20261223/stage3-supervised` and `build/gpu-throughput-20261223/stage3-fixed-contract`. Exact source snapshots are in `stage3-source-snapshot` and `stage3-fixed-source-snapshot` under the same build directory. The original manifest omitted the benchmark header and fixtures. Their snapshot hashes were added after the run.

The initial preflight reported 26 client IDs and 6% utilization. The fixed-contract preflight reported 27 and 8%. Earlier IDs were not recorded, so their identities cannot be reconciled. Further GPU work requires agreement on the observed background. The supervisor checks new clients and settled idle utilization. WDDM cannot attribute total utilization during the workload. Stage 3 performance confirmation remains pending. Strict selection and formal gates remain unchanged.

## Bottleneck observations

The profiles identify GPU kernel execution as the largest measured steady-state interval. One-shot process overhead and persistent startup also matter. The persistent KAT spent approximately 24–31 ms in CPU candidate recheck on the first three requests. This is a separate workload from the no-candidate profiles. Transfer waits overlap kernel execution. Achieved occupancy, stalls, cache behavior and energy remain unmeasured. Stage 4 hardware profiling requires a separate resource agreement.
