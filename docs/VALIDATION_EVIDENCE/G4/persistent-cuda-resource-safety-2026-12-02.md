# Persistent CUDA resource safety follow-up

**Recorded:** 2026-12-02 (Asia/Taipei)  
**Code source:** `8b335dc6b00db9be094b1df0111ad6ab332d7270`  
**Scope:** Focused Windows native RTX 3060 helper and parent/session lifecycle validation. No live pool or full parity-corpus run.

## Results

| Validation | Result | Coverage and limits |
| --- | --- | --- |
| CUDA initialization failure injection | **1/1 CTest PASS; 11 injected points** | A separate test-only Release build injected failures at all 9 bounded device-buffer allocation points and both CUDA event creation points. Each failed before publishing a ready frame; the cleanup counters matched the number of successfully created resources. No system-wide VRAM exhaustion was used. |
| Persistent helper search/cache contract | **1/1 PASS, twice** | Same child served multiple requests and 16 rapid sequential requests; the unchanged header reused the matrix, a header change rebuilt it, and a target-only change reused it. Candidate bytes matched the pinned-Core digest oracle. Bounded cancellation stopped at a 128-nonce batch boundary; the upper nonce boundary passed. |
| Hard child termination and fresh CUDA start | **PASS** | The test force-terminated an initialized helper during search. Its PID was present in the NVIDIA compute-process query before termination and absent afterward; the stdout reader thread stopped. A second complete contract run then initialized fresh CUDA children and passed. The query did not provide a process-attributed VRAM byte measurement. |
| Windows parent/session lifecycle | **4/4 CTest PASS** | MSVC Release tests covered process supervision, fake-child crash/restart with a bounded restart budget, failed-handshake retries, stale-generation discard and cancellation, persistent adapter shutdown, and parent-crash descendant cleanup. These use fake child processes and do not claim real-GPU restart under the same parent. |

The CUDA fault-injection and helper tests used VS 2022 Build Tools, MSVC
19.44.35230, CUDA Toolkit 13.3.1 / nvcc 13.3.73, and `sm_86`. The parent/session
tests used MSVC 19.44.35230 and Windows SDK 10.0.26100. The CUDA failure hooks
were enabled only in a separate validation build; no release candidate binary
or package was produced.

The cancellation sample processed 2,432 of 10,000,000 requested nonces before
the terminal response, in 128-nonce batches. Its measured write-to-terminal
interval was about 21 ms in that single run. This is a test observation, not a
formal latency threshold or a benchmark result.

The separate [10-minute RTX 3060 stability report](persistent-cuda-desktop-alpha-10m-2026-12-02.md)
records 61 process-resource samples and 62 process-tree samples, bounded miner
RSS/private bytes, handle and thread counts, cooperative exit, and confirmed
cleanup of the miner and helper descendants. WDDM process-attributed VRAM was
unavailable in that session; device-wide memory was not substituted.

## Remaining limits

These focused results do not pass G2 or G4, establish 24-hour behavior, or
replace Owner GUI acceptance. More repeated desktop start/search/cancel/stop
cycles and longer-duration resource observation remain for later acceptance.
The historical 24-hour soak remains **INCOMPLETE** and was not restarted.
Formal G0–G5, Distribution License Compliance, and ADR-0001 `Proposed` are
unchanged.
