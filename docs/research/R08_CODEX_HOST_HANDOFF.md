# R08 CPU precision handoff — 2026-12-10

Target: Edison host DESKTOP-PNBFBQE, native Windows and WSL, RTX 3060 (sm_86). This is a research handoff; formal G0–G5 gates and distribution clearance remain unchanged.

## Baseline and imported evidence

- Authoritative main was refreshed to 3dd7945840ee626a9cbde11051eef9e60e925937. PR #87 started at exact head 1b0bca6a0859b3bc68602cf0dafa0eda7db34da2 in a separate clean worktree.
- The full Research 08 report is on main. Both original CPU packages, all source, raw data, error cases, logs, manifests, and test inputs are now retained in docs/research/evidence/r08/original-packages/. Package integrity and license findings are in IMPORT_AND_LICENSE_NOTES.md.
- The two committed summary CSVs now match the original package bytes. The PR versions had an extra leading index column; it was removed by replacing them with the verified originals.
- Round-one observations remain exploratory: Q22 RNE 29,998/30,000 and Q28 RNE 30,000/30,000 across the documented follow-up inputs, against a system-libm mirror. Round two observed raw Q22 99,996/100,000 and Q28 100,000/100,000 against that mirror; tiered Q22→Q28→FP64 matched 100,000/100,000. These historical results alone are not consensus certification or speed evidence.

## P0 independent oracle — completed

- Pinned Core bc08108ceccd957c79040dc7fedc1d56d8d47f97 and OpenLibm 9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d were independently built/linked under WSL Ubuntu 24.04.4 with strict FP flags. No system libm was linked; compiler, source pins, linkage, symbol audit, and hashes are in independent-oracle-parity-2026-12-10.md.
- Five fixed KATs and all 100,000 round-two nonce digests matched byte-for-byte across the Core/OpenLibm oracle, strict system-libm mirror, and tiered candidate. No mismatch was observed. The stored Q22 failure was reproduced at row 9, cell 639 and the certificate reported row-truncation uncertainty.
- This result validates only the exact inputs and builds recorded in the report. It does not certify a general precision bound or replace the one-million-case study.

## Next implementation sequence

1. Freeze and hash a reproducible one-million-nonce corpus combining actual chain header templates, randomized templates, all nonce low bytes, boundaries, known Q22 failures, and numerical-boundary cases. Compare strict FP64, Q20, modular Q22, Q24, Q28, tiered fallback, integer-only uncertainty checks, and safe row-local fallback. Preserve every mismatch with complete digest bytes.
2. After the independent corpus review, add separately selectable experimental CUDA engines without changing the existing strict reference or default miner path.
3. Run offline RTX 3060 sm_86 benchmarks and record raw/effective rate, digest agreement, recall, registers, occupancy, spills, latency, VRAM, power, energy per hash, fallback, and initialization cost. Keep mandatory strict CPU candidate verification.
4. Do not connect to a live pool, change formal acceptance gates, or publish an unverified Miner binary. Long-duration stability work remains deferred while arithmetic is changing.
