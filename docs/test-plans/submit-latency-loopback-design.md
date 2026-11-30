# Deterministic Submit-Latency Loopback Design

**Status:** Test design only. No public pool is contacted. The existing implementation and PR #61 are not changed by this document.

## Measurement semantics

Use the current CLI timing names and keep each interval separate:

| Metric | Start and end | What it includes |
| --- | --- | --- |
| `submit_schedule_wait_us` | Starts when a locally verified candidate is ready and the live-pool submit-spacing gate is still closed; ends when the gate opens or the candidate/session is interrupted. | Time waiting for the configured minimum interval between submits, including receive/poll handling during that wait. It does not measure pool response time. It is normally zero in mock mode. |
| `submit_response_wait_us` | Starts after the `submit_sent` event and after the request has been written; ends when the matching response is accounted, or when the request deadline expires. | Local response wait and frame-processing time. It excludes candidate hashing, schedule wait, and submit socket-write time. |
| `submit_outcome_unknown` | Emitted when write, response wait, or response accounting ends without a conclusive response. | This is an unresolved outcome. It is not a rejection and has no invented reason. |

Correlate each timing with `session_id`, `connection_generation`, `job_generation`, `job_id`, and `share_correlation_id`. Preserve rejected `code`/`reason` as `unknown` when the fixture or pool protocol does not provide one. A local stale candidate is not a submitted share and has no pool response latency.

## Loopback fixture

Extend or add a deterministic TCP Stratum fixture bound only to `127.0.0.1` or `::1`. The fixture accepts a fixed schedule from a test file or command-line profile, not wall-clock randomness. It records monotonic timestamps for request receipt, scheduled response, disconnect, and job transition. Each test uses a fresh session and a stable, synthetic job/header/target.

The fixture must support these response policies:

1. Immediate accepted response.
2. Immediate rejected response with a fixture-supplied code/reason, plus a response with no reason to verify `unknown` handling.
3. Fixed delayed response (for example 25, 100, and 500 ms) with response order preserved.
4. No response until the miner's request deadline, then close the socket; the miner must report an unanswered submit as unknown.
5. An unrelated notification before the matching response; measure that the response wait includes receive/frame processing while preserving the submit correlation.
6. Disconnect before response, reconnect under a new `connection_generation`, and a delayed old-session frame that must not be counted as a response in the new generation.
7. `clean_jobs=true`, a new job, and difficulty update during submit-spacing wait; verify stale-generation handling separately from submitted-share response handling.
8. Two successive submit opportunities with fixture-controlled response delays shorter and longer than the submit-spacing interval. Test the schedule-gate duration with an injected monotonic clock so it is independent of hash speed; assert the response delay is never added to `submit_schedule_wait_us`.
9. Duplicate candidate/request input; assert only one wire submit and one terminal correlation result.

Use small fixed durations with generous test deadlines to avoid timing-flake assertions. Test the pure schedule-gate calculation with a fake monotonic clock; test response timings with the loopback socket fixture. Assert event ordering and nonnegative/bounded durations exactly, and compare elapsed-time measurements to fixture-controlled delay with a documented tolerance, not byte-identical microsecond values.

## Required assertions

- Every request, sent event, response, timeout/unknown event, and terminal accounting result carries the same `share_correlation_id` and the connection/job generation that created it.
- `submit_response_wait_us` begins after send and tracks only that request's response path. No response means unknown, never accepted or rejected.
- `submit_schedule_wait_us` measures only submit-spacing wait. It is not added to response wait or interpreted as pool latency.
- Old-generation candidates cannot be submitted after invalidation. A stale candidate is counted locally and is not reported as a pool rejection.
- Duplicate prevention remains effective across delayed or unanswered responses and reconnect. An ambiguous submit is not replayed automatically.
- No scenario changes POOL to SOLO, CPU to CUDA, or the configured endpoint. No public DNS lookup, external socket, or live-pool credential is present.
- Captured diagnostics are bounded and sanitized; no payout login, token, private key, or seed phrase enters fixture logs or exported support data.

## Evidence output

Emit one JSON summary per test case with fixture SHA-256, source SHA, binary SHA, case name, expected/observed outcome, all event counts, schedule-wait distribution, response-wait distribution, unanswered count, stale count, duplicate count, reconnect generation, exit code, and stop reason. Retain raw fixture event records only in the private local test directory; publish summarized synthetic evidence only after review.

This design does not reinterpret the six rejected responses in the historical RTX 3060 continuous POOL evidence. Their rejection reasons remain unknown.
