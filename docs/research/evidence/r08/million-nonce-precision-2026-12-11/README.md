# R08 P1 — One-Million-Nonce Precision Study

**Date:** 2026-12-11 (Asia/Taipei)
**Status:** Completed for this frozen screening corpus; experimental precision modes remain research-only.

## Source and environment

- Miner branch started at PR #87 head `e2c146181dd5704e22fcceaa587f4260496c88d6`.
- Independent consensus source: PEPEPOW Core `bc08108ceccd957c79040dc7fedc1d56d8d47f97`; OpenLibm `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`.
- Host: `DESKTOP-PNBFBQE`, WSL2 Ubuntu 24.04.4 x86-64, GCC/G++ 13.3.0.
- CPU probe flags: `-std=c++20 -O3 -fno-fast-math -ffp-contract=off -Wall -Wextra -Werror`.
- Probe elapsed time: 400.973 seconds for one million nonces. This is CPU research runtime, not a comparative performance result.
- The independent oracle is the separately built pinned Core/OpenLibm binary described in [P0 evidence](../independent-oracle-parity-2026-12-10.md). It links static OpenLibm and does not use system libm.

## Frozen corpus

The deterministic generator creates 400 distinct nonce-zero headers and expands the nonce schedule to one million cases:

- 10 historical Explorer headers from `tests/vectors/candidates/explorer-chain-4371217-4371226.jsonl`.
- 5 stored Q22 failure headers from the imported round-one and round-two research packages.
- 385 deterministic randomized headers, seed `20261211`.
- 2,500 nonces per header. The ordinary schedule spans `0..2497`; a known-failure fixture substitutes its pinned failing nonce for the final ordinary slot. Every header also includes `0xfffffffe` and `0xffffffff`.
- The schedule covers every nonce low byte (`0..255`) and both uint32 wrap boundaries.
- Expanded schedule SHA-256: `6845c2952ffb5f666814ecc2f8bf380a2785b2a4be418a60bdf4c5c8399ce821`.
- The committed template CSV SHA-256 is recorded in [the manifest](r08-million-manifest.json).

The corpus is a reproducible synthetic screening set, not one million independent historical blocks.

## Commands

Run from WSL Ubuntu with the pinned worktree and local build directory:

```bash
python3 tools/research/r08/generate_million_corpus.py \
  --repo-root /mnt/c/Users/yench/.codex/worktrees/r08-mixed-precision/pepepow-miner \
  --output-dir /mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million \
  --template-count 400 --nonces-per-template 2500 --seed 20261211

g++ -std=c++20 -O3 -fno-fast-math -ffp-contract=off -Wall -Wextra -Werror \
  /mnt/c/Users/yench/.codex/worktrees/r08-mixed-precision/pepepow-miner/tools/research/r08/precision_probe_million.cpp \
  -o /mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/precision-probe-million

/mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/precision-probe-million \
  /mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million/r08-million-templates.csv \
  /mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million-full

python3 tools/research/r08/compare_million_to_pinned_oracle.py \
  --oracle /mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/pinned-core-digest-oracle \
  --core /mnt/d/Dev/pepepow-deps/PePe-core \
  --openlibm /mnt/d/Dev/pepepow-deps/openlibm \
  --corpus /mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million/r08-million-templates.csv \
  --manifest /mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million/r08-million-manifest.json \
  --strict-reference /mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million-full/strict_reference_digests.csv \
  --report /mnt/c/Users/yench/Documents/ChatGPT/pepepow-miner/R08-import-20261210/build-r08/p1-million-full/pinned-core-oracle-report.json
```

The comparer verified that both dependency checkouts were clean at their exact pins. It invoked the independent oracle over 800 segments (two ranges per header) and compared each 32-byte digest in the strict transcript.

## Results

| Mode | Full digests equal | Digest mismatches | Branch-cell differences | Nonces with branch differences |
| --- | ---: | ---: | ---: | ---: |
| Strict FP64 reference | 1,000,000 / 1,000,000 vs Core/OpenLibm | 0 | 0 | 0 |
| FP64 + Q20 RNE | 999,892 / 1,000,000 | 108 | 36 | 14 |
| FP64 + modular Q22 UINT32 RNE | 999,970 / 1,000,000 | 30 | 2 | 1 |
| FP64 + Q24 RNE | 999,995 / 1,000,000 | 5 | 0 | 0 |
| FP64 + Q28 RNE | 1,000,000 / 1,000,000 | 0 | 0 | 0 |
| Whole-nonce Q22 → Q28 → FP64 fallback | 1,000,000 / 1,000,000 | 0 | 0 | 0 |
| Row-local Q22 fallback | 1,000,000 / 1,000,000 | 0 | 0 | 0 |
| Row-local Q28 fallback | 1,000,000 / 1,000,000 | 0 | 0 | 0 |

The strict FP64 transcript matched the independent pinned Core/OpenLibm oracle byte-for-byte: one million cases, zero mismatches, 800 compared segments. The oracle digest stream and strict reference digest stream both hash to `9f4c8b7660b5cb055097fac83aa63fe64caf7111b0d92af745602084314a08b8`.

The whole-nonce tier accepted Q22 for 998,057 cases, Q28 for 1,911 and strict FP64 for 32. Q22 uncertainty caused 131 branch fallbacks and 1,812 integer-boundary fallbacks; Q28 uncertainty caused 4 branch and 28 integer-boundary fallbacks. No interval-range fallback occurred. Both row-local variants matched all strict digests; Q22 fell back on 1,943 rows and replayed 61,929 strict prefix rows, while Q28 fell back on 32 rows and replayed 859 prefix rows. These are observed results on this corpus, not a proof of the interval certificate for all inputs.

Across 4.096 billion evaluated cells, the corpus contained no nonfinite values. The closest recorded row margin was `4.9949449021369219e-09`; a threshold-equality branch margin of zero was observed. Synthetic edge checks separately exercised the branch threshold and modular wrap interval boundaries, round-to-even ties (`0.5`, `1.5`, `2.5`) and truncation immediately below/at/above integer `5`.

Every mismatching case is preserved in `mismatches.csv` with the header, nonce, mixed intermediate and complete strict/candidate 32-byte digests (143 mismatch rows total). Target-threshold counts, full branch counters and synthetic numeric edge cases are also retained in this directory.

## Interpretation and limits

- Q20, modular Q22 and Q24 are not byte-exact on this corpus. Their target recall and false-positive counts are in `precision_summary.csv`; raw approximate outputs are not suitable for submission.
- Q28 had zero observed mismatches here, but that does not establish a general correctness bound. The adaptive and row-local variants depend on the current selector/error model and still need adversarial input review.
- The one-million run did not measure CUDA speed, candidate effective rate, power, or energy. It does not change any acceptance gate or default engine.
- The 73,285,817-byte `strict_reference_digests.csv` and the compiled probe remain local build artifacts rather than repository binaries. The strict transcript SHA-256 is `80449dffc833d6e457309b1ba74417ab51aa7f5ff0205521f3c6fdbde09eb2aa`; the checked-in comparer and generator can reproduce it. Complete digests for every mismatch are retained in the committed CSV.

## Artifact hashes

- Strict reference CSV: `80449dffc833d6e457309b1ba74417ab51aa7f5ff0205521f3c6fdbde09eb2aa` (local; not committed).
- Oracle comparison report: `c6a9eceb9c76dcee11de765a8d5bab02752de11405a4bf9309b030ff59630eaa`.
- Precision summary: `af23977dcee5675b599653c1df51e7561d66e89827fb9c64b7266af315d41d65`.
- Adaptive summary: `49818edd83674803bacd14b0cc5abb93c0499ac8c19b7a57bffe3134d5e96959`.
- Complete mismatch rows: `aae5129947e9519fa8dc677ffd83a5da3b41ecf4f7867e1bbfc527e069c6b40d`.
- Numerical edge cases: `3aca6decd6c8b25ec54af6d708296a5dec12e3d2c699d6dedae757c611c826f8`.
