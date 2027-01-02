# Diagnostics Event Schema

## Stage 9 socket wait events

The live CLI emits `socket_wait_selected` with `selected=event` when the
Windows event backend is selected. An unsuccessful event request emits
`socket_wait_fallback` with `requested=event`, `selected=poll`, `stage` and
`error_code`. The stage identifies event creation, registration, reset or an
unsupported platform. A failed unregister closes the session instead of
reusing the socket. Default poll emits neither event. Event requests remain
restricted to literal loopback endpoints. The common session envelope applies.

This document separates the **current v0.1.3 implementation event stream** from **proposed persistent-engine events**. It is a field map, not a promise of compatibility or a new formal schema version. The current implementation and tests remain authoritative for emitted field names. Missing causes remain `unknown`.

## Current v0.1.3 implementation (PR #61 merged head)

The current implementation uses newline-delimited JSON CLI events and does not declare a top-level schema version. The common event envelope includes `event`, `session_id`, and `event_time_us` where emitted. Event-specific fields are conditional; do not assume every event contains every correlation value.

| Event family | Current observed names | Correlation/meaning |
| --- | --- | --- |
| Session/connection | `run_started`, `authorized`, `handshake_failed`, `connect_failed`, `connected`, `retry_wait`, `reconnect_backoff_complete`, `runtime_limit`, `summary` | `session_id`; connection generation appears on connection/work events where emitted. A failed attempt is not necessarily a share event. |
| Job/work | `work_received`, `difficulty_update`, `job_transition`, `search_started`, `search_cancel_requested`, `search_metrics`, `timeout`, `runtime_limit` | `job_id`, `job_generation`, `connection_generation`, and `clean_jobs` where applicable. |
| Nonce/search | `nonce_cursor_error`, `nonce_space_exhausted`, `extranonce2_advanced`, `nonce_batch_exhausted`, `range_exhausted`, `search_error`, `candidate`, `stale_candidate`, `duplicate_candidate` | A local `stale_candidate` is discarded work; it is not a wire submission and not a pool rejection. Candidate data should use a share correlation ID when one is assigned. |
| Submission | `submit_request`, `submit_sent`, `submit_response`, `submit_outcome_unknown`, `submit_metrics` | `share_correlation_id`, job/connection generation, job ID, and timing fields where emitted. A response is conclusive only when matched to the request. |
| Accounting | `share_accepted`, `share_rejected`, `share_pool_error`, `share_classification` | Pool reply/accounting result. Unknown reject code/reason must remain `unknown`; no cause should be inferred from the aggregate. |

### CUDA `search_metrics` timing fields

The one-shot CUDA path retains its existing `cuda_child_startup_us`, `cuda_child_wait_us`, `cuda_child_cleanup_us`, `cuda_result_read_decode_us`, `cuda_job_prepare_us`, `gpu_kernel_us`, transfer, and helper/parent CPU recheck fields. It also reports parent-side `cuda_request_prepare_us` separately from child startup and result read/decode. The helper's additive lifecycle fields are emitted with `engine_lifecycle_timings_available`; unsupported/older helpers produce `null` values for these fields rather than implying that a measurement was zero:

- Host `steady_clock` wall: `cuda_device_discovery_wall_us`, `cuda_context_init_wall_us`, `device_buffer_allocation_wall_us`, `cuda_event_creation_wall_us`, `job_prepare_wall_us`, `host_to_device_wall_us`, `device_to_host_wall_us`, `helper_cpu_candidate_recheck_wall_us`, `device_buffer_cleanup_wall_us`, `cuda_event_cleanup_wall_us`.
- CUDA event elapsed: `matrix_prepare_cuda_event_us`, `gpu_kernel_cuda_event_us`.
- The helper wall intervals enclose CUDA event intervals where noted in [BENCHMARK_PROTOCOL.md](BENCHMARK_PROTOCOL.md). They are not exclusive duration buckets. Parent process startup/wait/result decode also overlap or enclose helper work.

### Current event interpretation limits

- The current stream is not a guarantee that the GUI captured every raw CLI event; historical GUI-filtered evidence must retain that label.
- A candidate, a locally stale candidate, a submit request, a sent request, a pool response, and final accounting are distinct stages.
- A submit with no matching response is unresolved (`submit_outcome_unknown`), not rejected or accepted.
- Do not combine historical evidence sets or infer that the six rejections in the v0.1.1 continuous POOL run were stale.
- Session/event identifiers are local correlation fields, not authentication tokens.

## Proposed persistent-engine events (not implemented by this document)

Proposed engine protocol records should carry a bounded frame version, `engine_instance_id`, `request_id`, `connection_generation`, `job_generation`, `job_id`, and an operation/event type. Search requests should include an immutable header/target snapshot and nonce range. Responses must echo engine/request/generation identifiers. Cancellation and shutdown should correlate to the in-flight request; diagnostics go to stderr and framed protocol output uses stdout only.

Candidate future event names (subject to prototype review):

- `engine_started`, `engine_ready`, `engine_request_accepted`, `engine_backpressure`, `engine_cancel_requested`, `engine_cancelled`
- `engine_result`, `engine_result_discarded_stale`, `engine_protocol_error`, `engine_child_exit`, `engine_restart_scheduled`, `engine_stopped`
- `candidate_cpu_recheck_started`, `candidate_cpu_recheck_passed`, `candidate_cpu_recheck_failed`

These names and fields are proposals, not current CLI events. The persistent child must never submit shares or hold payout credentials. Every returned candidate remains subject to complete CPU digest and target verification before submission eligibility.

## Bounded storage and privacy

Implementations must cap event/frame sizes, in-memory queues, and retained diagnostic files; apply rotation or bounded retention; and mark truncated exports explicitly. Sanitize endpoint credentials and payout login strings before export. Preserve rejected code/reason only when supplied by the peer/fixture. Never export private keys, seed phrases, or wallet credentials.
