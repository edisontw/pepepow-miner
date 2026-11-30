# Desktop Alpha v0.1.3 Owner Acceptance Checklist

**Purpose:** Record an Owner-operated private Windows test session. This is not a public release checklist and does not itself pass G1–G5 or Distribution License Compliance.

## Session record

- Owner / operator:
- Date and timezone:
- Windows edition, version, and build:
- Desktop Alpha package build SHA:
- GUI binary SHA-256:
- CLI binary SHA-256:
- CUDA engine binary SHA-256 (if used):
- CPU oracle binary SHA-256 (if used):
- NVIDIA driver, GPU model, and CUDA runtime (if used):
- Package directory before relocation:
- Relocated package directory:
- Test mode: `Mock` / `POOL` / `SOLO` (select one per session):
- Device: `CPU` / `NVIDIA CUDA` (select one per session):
- Endpoint and synthetic/local fixture name, if applicable:
- Resource and time limits chosen by the Owner:
- G0 prerequisite confirmed before any live-pool test:
- Explicit Owner authorization reference for any live-pool test:

## Checklist

| Check | Result (`PASS` / `FAIL` / `N/A` / `NOT RUN`) | Evidence / notes |
| --- | --- | --- |
| Launch the GUI from the private bundle and confirm the displayed build SHA matches the record. |  |  |
| Relocate the bundle to a path containing spaces; launch GUI and CLI. |  |  |
| Start with a restricted `PATH`; confirm bundled runtime dependencies load and record any missing-DLL message. |  |  |
| Confirm the default backend is visibly labeled Mock and no miner process starts until the Owner selects CLI and presses Start. |  |  |
| Select CPU and run only the chosen Mock or authorized localhost fixture. |  |  |
| Select NVIDIA CUDA and verify the selected engine and CPU oracle paths; confirm every returned candidate is CPU-rechecked. |  |  |
| Confirm POOL and SOLO remain explicit, visible choices; no mode or endpoint changes automatically. |  |  |
| Confirm unavailable GPU temperature or power telemetry is shown as N/A, not as zero or a fabricated estimate. |  |  |
| Confirm the dashboard distinguishes active search rate, whole-session rate, and accepted-work rate, including their time windows and unavailable status. |  |  |
| Exercise a known accepted response and a known rejected response only in Mock/loopback, or in an separately authorized live session. |  |  |
| Confirm Share Doctor distinguishes local stale candidates, sent shares, pool rejections, and unanswered submits; unknown details remain unknown. |  |  |
| Request cooperative Stop; record request-to-exit time, stop reason, and whether the GUI becomes ready for a new session. |  |  |
| Use tray Exit and window Exit; confirm they request Stop and wait for the miner to exit. |  |  |
| In the fake-process test only, force-kill the GUI and verify both fake CLI and fake grandchild terminate. Never terminate unrelated processes. |  |  |
| Export diagnostics; confirm the archive is bounded, readable, and contains no payout login or private wallet material. |  |  |
| Review log rotation, event truncation markers, and long-session memory/storage bounds. |  |  |
| Record the exact package checksum and verify every bundled runtime dependency is from the recorded package build. |  |  |

## Separate evidence and gates

- Keep `Mock`, localhost loopback, historical Windows CPU POOL, Owner GUI-filtered 37/37 POOL/SOLO, and historical RTX 3060 continuous POOL evidence in separate records.
- A local loopback or this checklist does not substitute for the applicable share-count and platform criteria in `docs/ROADMAP.md`.
- The 24-hour WSL localhost CPU soak is independent evidence. Record it `IN PROGRESS` until the one-shot checker verifies its process exit and provenance; do not promote it to G1 or a formal long-duration gate.
- Do not perform a new live-pool session without the Owner's explicit authorization for that run and its endpoint, payout address, resource bounds, and duration.
- Do not publish or distribute the private test bundle. Exact-package Distribution License Compliance remains a separate required gate.

## Session conclusion

- Outcome:
- Failures or unknowns:
- Evidence paths:
- Owner follow-up:
- This session changes no formal gate status unless separately reviewed and signed off:
