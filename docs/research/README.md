# PEPEPOW Miner research library

These documents are research and product-planning references, not current acceptance reports. Reports 01–03 retain their Traditional Chinese originals and separate English translations. Reports 04–06 are English Phase II research snapshots; their examined revisions are historical. Report 07 is an explicitly reconstructed working report, not recovery of the inaccessible original attachment. The current [roadmap](../ROADMAP.md), [architecture](../ARCHITECTURE.md), [research ledger](../RESEARCH_LEDGER.md), and [development status](../DEVELOPMENT_STATUS.md) supersede historical proposals and assumptions.

| Topic | English report | Traditional Chinese original |
| --- | --- | --- |
| 01 — HooHash V110, Stratum, correctness and licensing | [English](01_CORE_TECHNICAL_RESEARCH.en.md) | [繁體中文](01_CORE_TECHNICAL_RESEARCH.md) |
| 02 — Architecture, GPU performance, benchmarks and QA | [English](02_ARCHITECTURE_PERFORMANCE.en.md) | [繁體中文](02_ARCHITECTURE_PERFORMANCE.md) |
| 03 — Product requirements, UX, milestones and engineering plan | [English](03_PRODUCT_DEVELOPMENT_PLAN.en.md) | [繁體中文](03_PRODUCT_DEVELOPMENT_PLAN.md) |
| 04 — Persistent CUDA engine architecture and validation | [Research report](04_PERSISTENT_CUDA_ENGINE.md) | — |
| 05 — HooHash V110 performance engineering | [Research report](05_HOOHASH_V110_PERFORMANCE_ENGINEERING.md) | — |
| 06 — Stratum scheduling and share quality | [Research report](06_STRATUM_SCHEDULING_AND_SHARE_QUALITY.md) | — |
| 07 — Cross-platform lifecycle, security and distribution | [Reconstructed working report](07_CROSS_PLATFORM_LIFECYCLE_SECURITY_DISTRIBUTION.md) | — |
| 08 — HooHash V110 mixed precision and advanced acceleration | [Research report](08_HOOHASH_V110_MIXED_PRECISION_AND_ADVANCED_ACCELERATION.md) | — |

## R08 implementation evidence

- [Native RTX 3060 sm_86 mixed-precision and exact-path study](evidence/r08/cuda-sm86-mixed-precision-2026-12-11/README.md) — pinned Core/OpenLibm full-digest comparisons, one-million-nonce GPU parity, paired CUDA-event measurements, kernel resource outputs, mismatch fixtures, and explicit measurement limits. Research-only; no default engine or release gate changed.

Reports 04–06 retain their examined SHAs and historical evidence. Generated chat citation, filecite, and sandbox markers in these reports have been removed: report 04 uses its existing references where resolvable and explicitly retains the missing Owner-brief source gap; report 05 had no clickable URLs in its References section, so its source identifiers were removed without guessing; report 06 points to its in-document source sets, including Pool files pinned to the verified Pool main revision. Report 07 retains its reconstruction and source limitations. The [research integration review](../RESEARCH_LEDGER.md#phase-ii-research-04-07-integration-review) records the comparison against implementation, ADR-0001, event schema, benchmark protocol, and acceptance matrix. Original chat citation markers in reports 01 and 02 are historical pointers and are not treated as evidence. Consult the [source audit](../G0_SOURCE_AUDIT.md) and pinned primary sources before changing consensus or protocol behavior.

[Return to project README](../../README.md) · [Technical documentation index](../README.md)
