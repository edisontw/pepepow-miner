# Benchmark and Timing Protocol

**Status:** Measurement contract. It does not set a performance target or change a gate.

## General rules

- Compare only runs with recorded source, binary, profiler, OS, driver/runtime, device, job, nonce count, batch size, and configuration. Report version/platform differences instead of presenting them as before/after improvements.
- Use monotonic clocks for durations. Retain raw intervals and the clock source. Report sample count and distributions (at least median and p95 where sample size allows); include min/max only with the sample count.
- Distinguish wall-clock intervals, child-process wait, GPU-event intervals, CPU work, and network wait. These may overlap. **Do not sum overlapping values as exclusive time.**
- Define active search and whole-session rate by their actual numerator and denominator in every report. Do not compare to pool-side effective hashrate as though the denominator were the same.
- Mark instrumentation gaps `not measured` or `unknown`; do not infer hidden time as GPU kernel cost.

## Timing vocabulary

| Interval | Start → end | Classification and overlap |
| --- | --- | --- |
| Process wall | Parent begins child launch → parent completes child result handling and cleanup | Encloses child startup, context work, search, IPC/result handling, and teardown; it is an outer wall interval, not an additive component. |
| Child startup | Process creation begins → child reports protocol-ready | A subset of process wall. Does not isolate CUDA context initialization unless child instrumentation reports it separately. |
| CUDA context initialization | CUDA runtime/device context initialization begins → usable context | Subset of child startup on first initialization; may be amortized or cached in a persistent child. Report cold and warm values separately. |
| Job/matrix preparation | Immutable work accepted → matrix/device inputs prepared | May include CPU preparation, allocations, transfer, or kernel work depending on instrumentation. Record substeps where instrumented; do not double-count. |
| Host-to-device transfer | Transfer begins → transfer completion | Device/stream event interval. It may overlap host work and GPU execution if asynchronous. |
| GPU kernel | Kernel enqueue/event boundary → completion event | Device interval. It may overlap transfer, other streams, and CPU/socket work. State synchronization points and whether this is device elapsed time or host enqueue time. |
| Device-to-host transfer | Result transfer begins → completion | May overlap kernel or host work; preserve separate timestamps. |
| Child wait | Parent waits after request dispatch → child response/exit observed | Encloses GPU work, child scheduling, IPC, and response handling. It is not “kernel time.” |
| IPC | Frame write/read and correlation handling | Measure write, queueing, child dispatch, response delivery separately when possible. IPC may be included in child wait and process wall. |
| CPU candidate verification | Full CPU digest calculation and target comparison for returned candidate | Measure per candidate and count candidates. Required for every GPU candidate; no prefix-only checks. |
| Job waiting | No eligible work is being searched while waiting for/processing work | Report as wall-time category. It may overlap socket reads, submit response waiting, reconnect, or backoff. |
| Submit schedule wait | Candidate ready while submit spacing gate is closed → gate opens/interruption | Separate from pool response wait. Includes local receive/poll handling if the event loop continues during the interval. |
| Submit response wait | Request write completes/`submit_sent` timestamp → matching response is accounted or deadline expires | Includes socket receive/frame processing. Excludes hashing and scheduling wait. No answer is `unknown`, not a rejection. |
| Reconnect/backoff | Connection failure/reconnect delay boundaries | Report actual backoff and generations. It may overlap session wall but not active search time. |
| Startup/teardown | Parent/child initialization and cleanup boundaries | Keep parent startup, child startup, and teardown separately where available; the outer process wall encloses them. |

## Rate definitions

For a given run, define:

- **Active search rate** = hashes attributed to active search intervals ÷ union of those active intervals. If intervals overlap across workers, use the documented union or worker-time denominator consistently.
- **Whole-session rate** = completed hashes ÷ the miner session elapsed timer from its documented start to end. State whether connection, job preparation, submit handling, retries, and idle gaps are inside that timer.

Never silently substitute outer profiler wall time, process lifetime, configured runtime, or pool-estimated rate for either denominator. Include the exact numerator and duration alongside H/s.

## Interval model and overlap accounting

Store timestamped start/end pairs with an `interval_kind`, process/request/generation identifiers, and clock domain. A report may show a parent-child decomposition, but must mark enclosing/overlapping intervals. If an exclusive wall decomposition is needed, derive it from a declared partition of the wall timeline; do not derive it by summing independently instrumented categories.

Example: CUDA kernel and device-to-host timing may overlap in asynchronous streams; both can be enclosed by child wait and process wall. CPU socket polling may run during GPU execution. These values are useful for locating boundaries but are not mutually exclusive costs.

### Current one-shot CUDA lifecycle fields

The bounded-search helper's `timing` object retains the existing fields for compatibility and adds the following lifecycle measurements. `*_wall_us` fields use `std::chrono::steady_clock` on the helper host; `*_cuda_event_us` fields use CUDA event elapsed time. Older helpers may omit the added fields; report them as unavailable rather than zero in that case.

| Field | Boundary | Relationship |
| --- | --- | --- |
| `cuda_device_discovery_wall_us` | Host wall around `cudaGetDeviceCount` | May include CUDA runtime/device-discovery initialization. |
| `cuda_context_init_wall_us` | Host wall around `cudaSetDevice(0)` | Measures that API call, including primary-context initialization/current-device selection when needed; it is not an independent driver trace. |
| `device_buffer_allocation_wall_us` | Host wall around bounded `cudaMalloc` calls | Partial-allocation cleanup is measured separately. |
| `cuda_event_creation_wall_us` | Host wall around creation of the two timing events | Setup interval, before matrix work. |
| `job_prepare_wall_us` | Host wall around matrix seed/build submission and completion | Encloses `matrix_prepare_cuda_event_us`; do not add them. |
| `matrix_prepare_cuda_event_us` | CUDA event interval around matrix seed/build work | Device elapsed time nested in the host preparation wall interval. |
| `gpu_kernel_cuda_event_us` | Sum of per-batch CUDA event intervals | Search kernels plus hash preparation/candidate collection boundaries; may overlap H2D/D2H host wall time. |
| `host_to_device_wall_us`, `device_to_host_wall_us` | Host wall around synchronous copies | Preserve existing timing aliases; D2H can wait for queued kernels. |
| `helper_cpu_candidate_recheck_wall_us` | Host wall around the helper-side pinned-Core recheck | Does not replace or include the parent-side recheck. |
| `device_buffer_cleanup_wall_us`, `cuda_event_cleanup_wall_us` | Separate host walls around explicit `cudaFree` and event destruction | Excludes implicit CUDA runtime/context teardown at process exit. |

The parent separately reports request preparation (`cuda_request_prepare_us`), child startup, child wait, child cleanup, and bounded result-file read/decode. Request preparation covers temporary-path setup and command-line argument construction; process startup covers executable/argument conversion, redirected-handle setup and process creation. The response-file read/decode is the measured return path. These parent intervals enclose or border helper work and are not additive with helper timings. There is no per-byte IPC timing, and CUDA context teardown is not separately measured.

### Persistent CUDA IPC timing extension

The version-1 persistent child may include optional `persistent_startup_timings` on `ready`, `persistent_cuda_timings` on terminal search results, and `persistent_cuda_teardown_timings` on `shutdown_ack`. The parent requests these extensions with the persistent-helper `--timing-telemetry` capability argument; without it the child retains the exact legacy v1 message shapes. Older children may omit these extensions; missing values remain unavailable, while unknown extension fields still fail closed. The miner emits startup/request/IPC values under `persistent_cuda_startup`, `persistent_cuda_request`, and `persistent_cuda_ipc` in `search_metrics`, and teardown values in a one-time `persistent_cuda_teardown` event. Profiler distributions retain nested field names and separately count exact matrix-cache hits and misses.

A terminal `complete` response with candidates may stop after the processed prefix containing those candidates; candidate-free completion means exhaustion and must cover the full requested nonce range. Every candidate must remain inside the reported processed prefix and is rechecked by both the child and parent against the complete pinned-Core digest and target.

Startup fields measure device discovery, context selection/initialization, bounded buffer allocation, and CUDA event creation once for a child lifetime. Per-request fields distinguish matrix cache hit/miss, job preparation, matrix preparation event time, kernel event time, transfers, and helper-side full candidate recheck/count. Teardown reports event destruction and device buffer free after the final shutdown request. Parent-observed frame-send and response-decode are narrow wall intervals. `terminal_frame_receive_wait_wall_us` sums time blocked reading child response frames until completion; it includes child scheduling and CUDA execution (and any intervening cancellation acknowledgement), so it is a response-wait boundary, not pure IPC latency. It overlaps child work and must not be added to CUDA event or transfer intervals.

On POSIX, a persistent CUDA localhost profile must pass `--cuda-process-guard PATH` to `tools/profile_loopback_mining.py`; the profiler validates and forwards this existing child-process guard to the miner. One-shot profiles do not require the option.

## Required benchmark record

Record source and binary SHA-256, profiler/fixture SHA-256, host and OS build, CPU/GPU model, driver/runtime/compiler versions, thermal/power policy as observed (no automatic adjustment), job/header profile, nonce count, batch size, thread count, warm-up policy, start/end timestamps, event counts, rate formulas, distributions, failures, and instrumentation gaps. Keep live-pool samples, localhost fixtures, offline benchmarks, and GPU hardware tests separate.
