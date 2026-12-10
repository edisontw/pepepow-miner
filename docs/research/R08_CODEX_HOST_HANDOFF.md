# R08 research handoff — 2026-12-11

Target: Edison host DESKTOP-PNBFBQE, native Windows and WSL2, RTX 3060 (sm_86). This is an offline research handoff; formal G0–G5 gates, default engine, and distribution clearance remain unchanged.

## Baseline and imported evidence

- PR #87 started from exact head 1b0bca6a0859b3bc68602cf0dafa0eda7db34da2; the imported CPU research and independent P0 oracle evidence were committed at e2c146181dd5704e22fcceaa587f4260496c88d6.
- Both original CPU packages, source, raw data, error cases, logs, manifests, and reproduction inputs are retained under docs/research/evidence/r08/original-packages/.
- Round-one and round-two summary CSVs were corrected to match the original bytes after removing an added index column.
- P0 used Core bc08108ceccd957c79040dc7fedc1d56d8d47f97 and OpenLibm 9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d. Five KATs and 100,000 round-two nonce digests matched across the independent Core/OpenLibm oracle, strict system-libm mirror, and tiered candidate. The stored Q22 failure was reproduced at row 9, cell 639.

## P1 million-nonce study — completed for frozen corpus

See [the full report and retained evidence](evidence/r08/million-nonce-precision-2026-12-11/README.md).

- The strict FP64 transcript matched pinned Core/OpenLibm on 1,000,000 of 1,000,000 full digests. The clean pinned dependencies were checked and 800 oracle segments were compared.
- Raw Q20, modular Q22 and Q24 differed on 108, 30 and 5 digests respectively. Q28 had no observed difference on this corpus; that is not a proof of general exactness.
- Whole-nonce Q22 → Q28 → FP64 and row-local Q22/Q28 fallbacks matched the strict transcript on all one million cases. Fallback counts, complete mismatch digests, numerical edge rows and corpus hashes are retained.
- The corpus contains 10 historical headers, five known Q22 failure headers and 385 deterministic randomized headers. It covers all nonce low bytes and both uint32 boundaries. Broader adversarial-header search remains open.

## Next implementation sequence

1. Review the certificate selector/error state against adversarial numerical cases, then implement separately selectable opt-in CUDA Q28 and fallback prototypes. Keep the strict CUDA reference and default path unchanged.
2. Expand the exact sm_86 parity corpus, then compare full-digest rate, candidate recall, event latency, register/local-memory use, occupancy, memory, power and hashes per joule. Label diagnostic stage throughput separately from accepted miner hashrate.
3. Preserve strict CPU verification for every GPU candidate. Do not connect to a live pool, change formal acceptance gates, publish an unverified Miner binary, or restart the deferred 24-hour soak in this arithmetic-development phase.
4. Record source SHAs, commands, mismatches, measurements and exact-head CI for each focused PR. A Q28 zero-mismatch sample alone does not certify a release candidate.
