# Acceptance and Evidence Matrix

This document maps current evidence and planned tests. **Formal status is authoritative only in [`ROADMAP.md`](ROADMAP.md)** and the linked gate reports. A planned case or green mock test does not pass a release gate.

## Formal gates

| Gate | Current status source | Evidence boundary |
| --- | --- | --- |
| G0 Technical Validation | [`ROADMAP.md`](ROADMAP.md) and formal G0 sign-off | Previously accepted evidence; do not rerun unchanged large parity suites without a relevant source change. |
| Distribution License Compliance | [`THIRD_PARTY_NOTICES.md`](../THIRD_PARTY_NOTICES.md) | Independent exact-package gate; pending package-specific notices and review are not waived by G0 or local bundles. |
| G1 CPU / Stratum | [`ROADMAP.md`](ROADMAP.md), G1 evidence | Historical Windows CPU/POOL 992 accepted and 8 generic rejected remains separate from Desktop Alpha 37/37. Do not infer causes for the eight rejections. |
| G2 Desktop MVP | [`ROADMAP.md`](ROADMAP.md), Owner acceptance checklist | Initial Windows flows do not establish full workflows, Linux GUI/tray, sleep/recovery, or long-duration acceptance. |
| G3 Beta | [`ROADMAP.md`](ROADMAP.md) | Not started until its dependencies and package gates are satisfied. |
| G4 NVIDIA | [`ROADMAP.md`](ROADMAP.md), G4 evidence | Owner CUDA share sample, loopback profile, and soak are separate evidence. Every GPU candidate must retain full CPU digest recheck. |
| G5 AMD | [`ROADMAP.md`](ROADMAP.md) | Deferred; no physical AMD device evidence. |

## v0.1.3 evidence and validation map

| Area | Required focused evidence | Current boundary |
| --- | --- | --- |
| PR #61 exact head | Exact-head CI, review findings, mergeability, authorization | Integrated into main `395f3989c641ac26f34ef8088e78c5e3be38b6a2` from head `5ec451290fb8f48c896108a39a879acc47201d74`; 19/19 exact-head checks succeeded and Codex review reported no findings. This integration does not pass formal gates. |
| PR #62 / PR #63 v0.1.4 preparation | Documentation review, bounded Python protocol tests, exact-head CI and review | PR #62 merged docs-only; ADR-0001 remains Proposed. PR #63 exact head 2bd2d1454dd7f22baf22dc633e366cfe04cfd4e5 passed 20/20 focused Windows Python tests and exact-head Windows Server 2022/Ubuntu 24.04 CI; review reported no major issues. This is a protocol reference only, not C++/CUDA implementation, GPU acceptance, or a gate change. |
| 24-hour localhost soak | Source/binary/profiler hashes, actual elapsed time, complete event counts, rate definitions, RSS distribution, stop latency, cooperative exit, localhost-only evidence | Independent pending stability observation. One scheduled verifier only; no restart and no G1–G5 promotion. |
| GUI child cleanup | Windows fake CLI + fake grandchild forced-GUI-exit containment; fake CLI exit while GUI remains open; cooperative Stop/Exit; setup failure; handle inheritance; nested jobs; startup/cancel races; no unrelated PID termination | Candidate remains unaccepted until focused native Windows build and tests pass. Linux path needs regression coverage. |
| GUI behavior | Start/Stop, exit, failure messaging, tray, mode/device selection, telemetry N/A, diagnostic export, English/Traditional Chinese, 100–200% DPI and resize | Owner real-machine checklist; mock behavior is not physical acceptance. |
| Owner bundle | Source/binary/runtime provenance, checksums, relocated directory, restricted PATH smoke | Private Owner test bundle only; not a public release while distribution compliance is pending. |

## v0.1.4 prototype matrix

| Contract | Deterministic acceptance case | Evidence expected |
| --- | --- | --- |
| Framing | Valid versioned frame; truncated header/body; malformed payload; oversized declared and actual body | Bounded parser rejects invalid input without unbounded allocation or stdout diagnostics. |
| Identity/correlation | Engine instance ID and request ID echoed; duplicate/out-of-order response | Only the matching in-flight request can complete. |
| Work snapshot | Request uses an immutable copy of full header, target, job ID and generations | Later caller mutation cannot alter dispatched work. |
| Nonce range | Zero count, last valid nonce, wraparound, out-of-range count | Invalid or wrapping range is rejected before dispatch. |
| Backpressure | Send a second search while one is in flight | Second request is rejected or held by a bounded policy; no unbounded queue. |
| Cancellation | Cancel arrives while mock child is busy searching | Reader accepts cancellation independently of search execution; termination is cooperative within a stated bound. |
| Stale result | Change job/connection generation before response | Result is discarded and never reaches submit/candidate accounting. |
| Process lifecycle | Child exits, malformed output, restart cap reached, parent stop | Bounded restart policy and child cleanup; no orphan process. |
| Digest boundary | Mock candidate reaches verifier interface | Every candidate requires complete CPU digest/target verification before it can be considered submit-eligible. |
| Submit timing | Immediate/delayed/no response, disconnect/reconnect, old generation, duplicate candidate | Schedule wait, response wait, unanswered outcome, generation, and duplicate prevention are separately asserted. |

## Evidence reporting fields

For every validation record, capture source SHA, build configuration, binary SHA where relevant, fixture/profiler SHA, host/OS/toolchain, command, result, event counts, elapsed time, and limitations. Keep Owner-reported, Codex-executed, CI, mock, loopback, and physical-device evidence explicitly labeled. Record unknown causes as `unknown`.
