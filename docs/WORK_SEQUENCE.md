# Engineering Work Sequence

**Updated:** 2026-11-30 (Asia/Taipei)
**Status authority:** [`ROADMAP.md`](ROADMAP.md) remains the only authority for formal G0–G5 and distribution-gate status. This queue records engineering dependencies, not acceptance.

## Current integration boundary

- PR #61 integrated the v0.1.3 reliability candidate from exact head `5ec451290fb8f48c896108a39a879acc47201d74` as main merge `395f3989c641ac26f34ef8088e78c5e3be38b6a2`. Its exact-head checks and Codex review passed; formal G0–G5 and distribution states remain unchanged.
- PR #62 carries the documentation-only v0.1.4 preparation. Its base includes the integrated PR #61 main, and its evidence links and formal-status wording have been reviewed. ADR-0001 remains Proposed; merging design documents does not adopt the persistent-engine architecture.
- The WSL localhost-only 24-hour CPU soak is a separate stability observation. Run its one-shot verifier at the scheduled time, preserve provenance, and record PASS only if the verifier's actual evidence satisfies its checks. It is not a sole condition for PR #61 integration and cannot pass G1–G5.
- The GUI process-tree cleanup candidate is isolated in its existing worktree. Preserve its uncommitted edits and do not build or run process-heavy tests while they would materially interfere with the soak.

## v0.1.3 reliability sequence

1. Keep the one-shot soak verifier pending until its scheduled time; record PASS, FAIL, INCOMPLETE, or PENDING from actual evidence.
2. Complete the GUI child-lifecycle static review and focused Windows test matrix. Use only fake CLI and grandchild processes created by the test. Verify containment from process creation, failure-closed setup, non-inherited handles, cooperative stop, forced GUI exit, child-exit cleanup, nested-job behavior, and startup races. Linux behavior must remain unchanged.
3. Run focused native Windows build/tests when the soak no longer needs isolation. Commit and request review only after process-tree cleanup evidence is complete.
4. Update evidence and owner checklist without changing formal gate status. Keep public distribution blocked by the separate distribution-license gate.

## v0.1.4 foundation sequence

1. Review ADR-0001 and the submit-latency fixture design against current implementation and primary-source evidence. Keep architectural choices Proposed until a separate decision is recorded.
2. Add engineering contracts for work sequence, acceptance mapping, benchmark timing, current/proposed event schemas, and ADR navigation.
3. Implement an opt-in, GPU-free persistent-engine IPC prototype. Keep one-shot CUDA search as the default and correctness baseline. Test bounded/versioned framing, correlation, immutable snapshots, generations, nonce bounds, one in-flight request, cancellation during active search, stale results, malformed frames, child death, bounded restart, and cleanup.
4. Reuse and extend deterministic loopback submit fixtures only where coverage is missing. Measure schedule wait separately from response wait; include unanswered/delayed responses, reconnect generations, stale candidates, and duplicate prevention.
5. Review Deep Research 04–06 if and when published. Compare each actionable conclusion with ADR-0001 and primary evidence; label decisions adopted, pending validation, rejected, or deferred. Research publication does not block the preceding work.
6. Only after mock contract and lifecycle tests pass, design a small real-CUDA prototype and compare it with the preserved one-shot baseline on the same host, build, workload, and measurement protocol.

## Cross-platform work after this sequence

Prepare native Linux CLI/compiler and GUI validation requirements after the v0.1.3 reliability boundary is stable. Do not claim CUDA support on Linux without a native compiler/runtime/device run. AMD remains deferred without physical-device evidence. Long-duration stability, Owner GUI acceptance, G1–G5, and distribution compliance remain separate acceptance items in the roadmap.
