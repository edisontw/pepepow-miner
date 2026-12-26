# Batch 256 socket-event stability comparison

## Result

The Owner-approved local test completed in 286.61 of 450 seconds. The
30-second idle average was 15.69%. Observed GPU temperatures ranged from
32 to 51 °C. The supervisor reported no stop condition. No public pool was
contacted, system settings were unchanged and unrelated services were not
stopped.

The same strict CUDA helper and pinned oracle were used for both miners.
Two reversed pairs used 60-second windows, batch 256 and 512 nonces per
search. The miner's whole-session timer includes setup and shutdown.

| Pair | Baseline whole H/s | Socket-event whole H/s | Paired gain |
| --- | ---: | ---: | ---: |
| 0 | 6,492 | 8,110 | +24.92% |
| 1 | 6,510 | 8,113 | +24.63% |

Median paired whole-session gain was **+24.77%**. Active search changed by
−0.26%. Host backend-minus-worker time was 15.82–15.96 ms per search for
baseline and 0.32–0.33 ms for the candidate. The kernel and digest arithmetic
were unchanged.

## Burst updates

Each miner received 100 bursts of three job notifications, plus the initial
job. The probe requested a 10 ms interval between bursts and 1 ms between
notifications. Actual timing also includes OS scheduling. Intermediate jobs
can be superseded. All 100 replacement rounds per miner completed with no
observed stale submission.

| External observation | Baseline median / p95 / max | Socket-event median / p95 / max |
| --- | ---: | ---: |
| Cancel request | 0.66 / 0.90 / 0.98 ms | 0.66 / 0.90 / 0.99 ms |
| Stale classification | 18.68 / 19.28 / 86.16 ms | 18.59 / 19.18 / 87.96 ms |
| Replacement start, from first notification | 47.39 / 48.09 / 115.46 ms | 47.20 / 48.01 / 116.99 ms |

Stop-to-exit was 96.31 ms for baseline and 90.90 ms for socket-event.

The stop measurement includes process teardown. Event timing includes reader
scheduling and is not a pool network latency measurement.

## Decision

The socket-event candidate retained its session gain in both longer pairs
and showed comparable observed burst latency. The evidence supports an
opt-in integration review. The candidate remains a Windows loopback-only
research target and the default stays unchanged. Two 60-second pairs do not
establish long-duration production stability. Stage 7 remains NO-GO and
Stage 4.1 hardware counters remain unavailable.

The [machine-readable record](socket-event-stability-gpu-20261225.json)
contains artifact identities, profile hashes, timing totals and latency
distributions. Raw records remain in
`build/stage8-20261225/socket-event-gpu-stability/` on the development host.
The [previous comparison](socket-event-wait-gpu-20261225.md) covers 64, 128
and 256 batches. Further GPU execution requires fresh Owner approval.
