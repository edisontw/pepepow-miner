# v0.1.4 Preparation

These documents are proposals and test plans based on current `main` `3f0b6b1a3f141328694b0fad19ce9cfcb921130d`. They do not implement a persistent engine or change any formal acceptance gate.

- [ADR-0001: Persistent CUDA Engine Process](../adr/0001-persistent-cuda-engine.md)
- [Deterministic Submit-Latency Loopback Design](../test-plans/submit-latency-loopback-design.md)
- [Desktop Alpha v0.1.3 Owner Acceptance Checklist](../test-plans/desktop-alpha-v013-owner-acceptance-checklist.md)

The one-shot CUDA engine remains the current implementation, correctness comparison, and benchmark baseline. Any prototype starts with mock IPC and fake-process lifecycle tests before a controlled local RTX 3060 comparison.
