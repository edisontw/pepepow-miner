# v0.1.4 Preparation

These documents are proposals and test plans prepared against main `395f3989c641ac26f34ef8088e78c5e3be38b6a2`, which includes PR #61 from exact head `5ec451290fb8f48c896108a39a879acc47201d74`. They do not implement a persistent engine or change any formal acceptance gate.

- [ADR-0001: Persistent CUDA Engine Process](../adr/0001-persistent-cuda-engine.md)
- [Deterministic Submit-Latency Loopback Design](../test-plans/submit-latency-loopback-design.md)
- [Desktop Alpha v0.1.3 Owner Acceptance Checklist](../test-plans/desktop-alpha-v013-owner-acceptance-checklist.md)

The one-shot CUDA engine remains the current implementation, correctness comparison, and benchmark baseline. Any prototype starts with mock IPC and fake-process lifecycle tests before a controlled local RTX 3060 comparison.
