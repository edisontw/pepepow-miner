# v0.1.4 Preparation

These design and test documents are maintained against current main `dd3a88c65c0e48b06878bf22a426fa4f6ea1fc49`, which includes PR #61 (`395f3989c641ac26f34ef8088e78c5e3be38b6a2`) and PR #62 (`2dad37c962d73dce45920418248b6f6362a837b4`). PR #63 (`2bd2d1454dd7f22baf22dc633e366cfe04cfd4e5`) adds a Python mock protocol reference and focused tests only; it is not a C++/CUDA engine or HooHash validation. ADR-0001 remains Proposed, one-shot CUDA remains the default, and no formal gate or release status changed.

- [ADR-0001: Persistent CUDA Engine Process](../adr/0001-persistent-cuda-engine.md)
- [Deterministic Submit-Latency Loopback Design](../test-plans/submit-latency-loopback-design.md)
- [Desktop Alpha v0.1.3 Owner Acceptance Checklist](../test-plans/desktop-alpha-v013-owner-acceptance-checklist.md)
- [Research 04–07 integration decisions and evidence limits](../RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review)

The one-shot CUDA engine remains the current implementation, correctness comparison, and benchmark baseline. Any prototype starts with mock IPC and fake-process lifecycle tests before a controlled local RTX 3060 comparison.
