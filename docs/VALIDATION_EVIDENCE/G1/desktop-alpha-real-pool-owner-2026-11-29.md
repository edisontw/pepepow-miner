# Desktop Alpha real POOL acceptance — Owner report (2026-11-29)

## Provenance and evidence limits

- The Owner manually operated the relocated Windows Desktop Alpha bundle built from main `5991c5b93ace6e7d91e28a2757b2d6e3708ce124` (PR #54).
- The GUI used its real Miner CLI backend in POOL mode against `pool.pepepow.net:39333`; these results are distinct from mock-backend tests.
- The Owner reported successful connection, authorization, work search, share submission, and accepted responses for both CPU and CUDA modes.
- The Owner did not supply the original unfiltered Miner JSONL. The later-supplied event file is a GUI-filtered view of real CLI events, not original Miner output; it contains no payout address or login. It is preserved separately without adding reconstructed event fields.
- The filtered event file has ordered `run_started`/`summary` blocks and relative `elapsed_ms` samples, but no absolute start/end timestamps or per-share nonce/full-digest fields. It records one worker for each configuration; it does not contain OS-level CPU, memory, or GPU resource samples. Do not infer missing fields or treat the filtered view as raw Miner output.
- The reported H/s values are approximate local rates calculated from `search_metrics` cumulative search time. They are short-run observations, not pool-side effective hashrate or a benchmark.

## POOL results recorded in PR #55

| Mode | Submitted / accepted / rejected | Hashes | Candidates | Stale candidates | CPU recheck | Invalid | Pool errors | Stop reason | Approx. local hashrate |
| --- | ---: | ---: | ---: | --- | ---: | ---: | ---: | --- | ---: |
| CPU | 7 / 7 / 0 | 1,536 | 9 | 1 | not applicable | 0 | 0 | `stop_file` | 7,137 H/s |
| CUDA | 10 / 10 / 0 | 1,920 | 11 | 1 | 11/11 passed | 0 | 0 | `response_goal` | 821 H/s |

This is the first Owner Desktop Alpha CPU/CUDA real-POOL acceptance reported for the project and the first reported CUDA real-pool accepted shares. It demonstrates a successful bounded live path for this Windows bundle and endpoint. It does not establish rejection-rate confidence, block discovery, payment, cross-platform parity, or long-duration stability.

## GUI-filtered POOL and SOLO event reconciliation

The Owner-provided [`desktop-alpha-owner-2026-11-29-gui-events.jsonl`](desktop-alpha-owner-2026-11-29-gui-events.jsonl) contains **242 valid GUI-filtered event records** from the real Miner CLI backend. All four sessions have `backend=cli`; Mock events are not included. Each record retains only selected event fields and remains distinct from the earlier two-row POOL aggregate JSONL above.

Sessions are grouped in file order between each `run_started` and its following `summary` event. The four non-overlapping blocks are POOL/CPU (records 1–50), POOL/CUDA (51–112), SOLO/CUDA (113–174), and SOLO/CPU (175–242).

| Mode | Device | Event records | Submitted | Accepted | Rejected events | Candidates | Stale candidates | CPU recheck | Hashes | Invalid | Pool errors | Workers | Stop reason |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | --- | ---: | ---: | ---: | ---: | --- |
| POOL | CPU | 50 | 7 | 7 | 0 | 9 | 1 | N/A | 1,536 | 0 | 0 | 1 | `stop_file` |
| POOL | CUDA | 62 | 10 | 10 | 0 | 11 | 1 | 11/11 passed | 1,920 | 0 | 0 | 1 | `response_goal` |
| SOLO | CUDA | 62 | 10 | 10 | 0 | 11 | 1 | 11/11 passed | 2,304 | 0 | 0 | 1 | `response_goal` |
| SOLO | CPU | 68 | 10 | 10 | 0 | 12 | 2 | N/A | 1,102 | 0 | 0 | 1 | `response_goal` |
| **Total** | — | **242** | **37** | **37** | **0** | **43** | **5** | **22/22 CUDA candidates** | **6,862** | **0** | **0** | — | — |

The event-level totals reconcile as **POOL 17/17 accepted** (7 CPU + 10 CUDA) and **SOLO 20/20 accepted** (10 CPU + 10 CUDA), for **37/37 accepted** across the four configurations. The 17 POOL responses are the same results already recorded above and in PR #55; they are not added a second time. No `share_rejected` event appears in the supplied filtered records, and each session summary reports zero invalid shares and zero Pool errors.

The filtered events retain 22 CUDA `candidate` records, and all 22 carry `cpu_recheck=passed`. This is consistent with the pinned-Core full-digest CPU recheck path: the CUDA process result is rechecked by the CPU worker and compared for both digest and header before `SearchStatus::Found` is returned and the CLI emits the candidate event (`include/pepepow/cuda_search_process.hpp`, `search_cuda_with_process`; `tools/offline_stratum_miner.cpp`, candidate event emission). The JSONL is a filtered event view, not a replacement for raw per-share nonce/digest evidence.

## Gate status

- **G1 remains NOT PASSED.** The existing acceptance plan requires at least 1,000 answered shares for each major platform/mode configuration and also requires outstanding Linux and reconnect/failover conditions. The Windows Desktop Alpha now has initial POOL and SOLO results in four configurations, totaling 37/37 accepted; each configuration remains below the required sample size. Preserve the separate historical Windows CPU CLI run of 1,000 replies (992 accepted, 8 generic rejected); do not combine it with these GUI sessions or repeat it.
- **G2 remains NOT ACCEPTED.** This Owner-operated live flow adds Windows GUI-to-real-CLI evidence, but does not complete clean-install, full user-flow, sleep/resume, long-duration, or Linux GUI/tray acceptance.
- **G4 remains NOT ACCEPTED.** CUDA produced 10 accepted POOL and 10 accepted SOLO shares; all 22 candidate events passed CPU recheck. Per-configuration sample requirements, Linux CUDA, and long-duration driver/resource observation remain open.
- Distribution License Compliance remains a separate pre-release gate. This is local Owner testing evidence; it does not authorize public binary distribution.
