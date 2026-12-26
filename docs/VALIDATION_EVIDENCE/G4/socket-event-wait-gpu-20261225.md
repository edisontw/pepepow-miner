# Windows socket-event GPU comparison

## Result

The Owner-approved local comparison completed in 167.06 of 300 seconds.
The 30-second idle average was 15.42%. Observed GPU temperatures ranged
from 30 to 44 °C. The supervisor reported no stop condition. No public pool
was contacted, system settings were unchanged and unrelated services were
not stopped.

The baseline and socket-event candidate used the same strict CUDA search
helper and pinned oracle. The helper matches the previously validated Stage 8
artifact. No digest arithmetic changed. Each batch size used two reversed
pairs of ten-second localhost profiles with 512 nonces per search.

| CUDA batch | Baseline whole H/s | Socket-event whole H/s | Median paired gain | Active gain |
| --- | ---: | ---: | ---: | ---: |
| 64 | 2,915–2,927 | 3,216–3,221 | +10.19% | +0.19% |
| 128 | 4,011–4,019 | 4,589–4,595 | +14.38% | +0.02% |
| 256 | 6,433–6,453 | 8,053–8,055 | +25.00% | −0.32% |

The host backend-minus-worker interval fell from approximately 15.6–15.9 ms
per search to 0.30–0.32 ms. The GPU kernel itself showed little active-rate
change. The whole-session result includes time-based stopping and different
completed nonce counts.

## Job updates and stopping

Each variant and batch received six local job replacements. All replacements
were classified as cancelled and the new job started. The probe observed no
candidate or submission during replacement or shutdown.

| Batch | Cancel median, baseline / event | Replacement-start p95, baseline / event | Stop-to-exit, baseline / event |
| --- | ---: | ---: | ---: |
| 64 | 0.774 / 0.776 ms | 31.781 / 31.738 ms | 70.267 / 104.593 ms |
| 128 | 0.745 / 0.781 ms | 34.251 / 34.606 ms | 103.364 / 88.228 ms |
| 256 | 0.793 / 0.785 ms | 36.716 / 37.416 ms | 69.453 / 99.487 ms |

At batch 256 the replacement-start median was 9.183 ms for baseline and
15.674 ms for the event candidate. Six updates per group give limited tail
evidence. Stop-to-exit includes process teardown. External observation also
includes event delivery and reader scheduling.

## Decision

The socket-event candidate merits further research, especially at batch 256.
Keep it loopback-only and default-off. Repeat longer paired sessions and
job-update stress tests before considering a default change. The measurements
do not establish production pool throughput or network latency. Stage 7 remains
NO-GO and Stage 4.1 hardware counters remain unavailable.

The [machine-readable record](socket-event-wait-gpu-20261225.json) contains
artifact identities, profile hashes, rates, timing totals and limitations.
Raw profiles and the supervisor receipt remain under
`build/stage8-20261225/socket-event-gpu-extended/` on the development host.
The [CPU study](socket-event-wait-cpu-20261225.md) describes the candidate.
Any new GPU execution requires fresh Owner approval.
