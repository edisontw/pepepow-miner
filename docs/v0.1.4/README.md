# v0.1.4 Preparation

These design and test documents are maintained against current main `09054ad9936f838aa7db3532a7d25d9714bd7dcd`, which includes PR #65 (share-target helper), #66 (C++ engine interface), and #67 (submit-latency fixture response fix), in addition to PRs #61–#64. PR #63 remains a Python mock protocol reference; PR #66 adds only a C++ interface and adapter for the existing one-shot child process. No persistent CUDA engine or HooHash validation is claimed. ADR-0001 remains Proposed, one-shot CUDA remains the only selected implementation, and no formal gate or release status changed.

- [ADR-0001: Persistent CUDA Engine Process](../adr/0001-persistent-cuda-engine.md)
- [Deterministic Submit-Latency Loopback Design](../test-plans/submit-latency-loopback-design.md)
- [Desktop Alpha v0.1.3 Owner Acceptance Checklist](../test-plans/desktop-alpha-v013-owner-acceptance-checklist.md)
- [Research 04–07 integration decisions and evidence limits](../RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review)

The one-shot CUDA engine remains the current implementation, correctness comparison, and benchmark baseline. Any prototype starts with mock IPC and fake-process lifecycle tests before a controlled local RTX 3060 comparison.

PR #66 now provides the C++ `ICudaSearchEngine` immutable work-snapshot boundary and a one-shot adapter around the existing child-process path. Native contract tests, exact-head CI, and review passed. No persistent child, CUDA context reuse, or runtime engine selection is implemented. PR #65 separately extracted the existing share-target conversion into a pure helper with pinned pool vectors and target comparison boundaries. The 24-hour CPU soak remains a separate pending observation; it does not block these targeted code integrations or pass a formal gate.
