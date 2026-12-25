# Research 08-B — Round 2: bounded modular precision and tiered fallback

**Date:** 2026-12-10 (Asia/Taipei). Offline CPU experiment; no production changes, pool access, GPU tests, or GitHub writes. This is a follow-up to `R08_AB_CPU_PRECISION_ROUND1.md`, not a replacement for the full Research 08 report.

## Executive result

In 100,000 new synthetic header/nonce pairs (40 independently seeded header templates, 2,500 nonces each), Q22 RNE produced four full-digest mismatches against the system-libm FP64 semantic mirror. The proposed conservative error-interval gate flagged every one; Q28 RNE produced no observed mismatches but five uncertainty flags. The tiered path Q22 → Q28 → FP64 matched the mirror in every case. The independent pinned Core/OpenLibm oracle remains unavailable in this container (GitHub DNS resolution failed); these are **experimentally verified mirror-relative results, not consensus certification**. No speed claim is made.

| Configuration | Raw digest matches | Branch-divergent nonces | Certified without fallback | Uncertain branch | Uncertain row truncation | Raw mismatches caught | Certificate failures |
|---|---:|---:|---:|---:|---:|---:|---:|
| Modular Q22 RNE | 99,996/100,000 | 0 | 99,818 | 15 | 167 | 4/4 | 0 |
| Modular Q28 RNE | 100,000/100,000 | 0 | 99,995 | 0 | 5 | 0/0 | 0 |

Tiered decisions: 99,818 Q22 (99.818%), 177 Q28 (0.177%), 5 FP64 (0.005%); 100,000/100,000 final matches. The Q22 gate conservatively flagged 178 already-correct digests. Q28 flagged five already-correct digests. Four raw Q22 failures were at row truncation, not branch divergence. Each is retained in the shard mismatch CSVs with header, nonce, reference/candidate digest and first uncertainty location.

Combined with round 1's 30,000 non-overlapping synthetic inputs: 129,994/130,000 raw Q22 RNE matches (99.995385%) and 130,000/130,000 Q28 RNE matches. Do not combine the tiered results with round 1: round 1 did not exercise the certificate. The one-sided 95% upper bound on failure for zero observed failures among 100,000 independent identically distributed trials is approximately 0.002996%; the independence assumption is not established for clustered synthetic header templates and this does not address oracle identity.

## Mathematical certificate (conditional)

Let a reference row be the sequential binary64 sum of nonnegative terms `t`, using the same matrix, nonlinear input, nonlinear output, binary64 operation order, and library. Let `q` be the modular fixed-point sum with F fractional bits and modulo 1024, rounded per complete term to nearest-even. Maintain an integer error radius E measured in fixed-point ticks; reset it per row while carrying the previous cell's selector and its radius across row boundaries.

For a contribution guarded below 80,000, the 64-term row remains below 5,120,000 < 2^23. The strict round-to-nearest binary64 addition error is at most 2^-31 real units. A fixed-point term conversion incurs at most 0.5 tick of error; for F=22 or F=28 the addition error is at most 2^-9 or 2^-3 ticks, respectively. Consequently **one tick per nonzero-nibble update** bounds both errors conservatively, provided the reference term is identical and finite. Zero-nibble terms are exactly zero for the normal finite transform and do not enlarge the radius. If a term exceeds the range guard or if preconditions fail, do not certify it. The original mirror aborts for nonfinite transforms rather than modeling Core's exceptional loop. Simple precomputed terms must retain the same binary64 operation order. The proof does not cover an altered transcendental implementation or a different matrix rounding policy.

At each cell, inspect the interval `[q-E,q+E]` in modular coordinates from the **previous** cell. Reject if it crosses the 1024 wrap or the selector threshold. If wholly on the complex side (`upper <= floor(binary64(0.02) * 2^(F+10))`) or wholly above it (`lower > limit`), the branch agrees, so the next term semantics and induction remain valid. The scaled reference threshold is not rounded to nearest; the floor plus conservative integer interval handles the inclusive comparison. At row end, reject if the interval allows a different integer floor; otherwise the retained low eight bits are identical, despite discarding multiples of 1024. Reset the row sum to zero but not the previous selector. If all row bytes are certified, final XOR and BLAKE3 receive identical inputs. No reliance on a hash being numerically close is needed.

Q22 has a 32-bit modulus, while Q28 needs a 38-bit modular representation. The **certificate prototype uses uint64 arithmetic and tables for both**, explicitly masks the modulus, and is not a CUDA implementation or measured INT32 speedup. The earlier round-1 LUT prototype used true uint32 accumulation. A future CUDA Q22 implementation should use 32-bit modular arithmetic plus a small integer radius, comparing distances without unsigned wrap. For Q28 consider a wide accumulator. The current conservative gate returns on first uncertainty and recomputes a whole nonce; row-only fallback or exact local repair is a future experiment, not implemented.

### Reproduced prior failure

Round 1, third corpus job 3 nonce 367, zero-based row 9:

- Strict mirror row: `60050.999999896798`.
- Reference residue: `658.99999989679782`.
- Q22 residue: `659.00000023841858`.
- The floor crosses an integer boundary, changing the row-pair byte at index 4 and ultimately the full digest. Selector agreement is insufficient.
- The certificate returned row-truncation uncertainty (reason 2, zero-based cell 639), successfully detecting the failure before using the digest.

The `fixture.txt` reproduces the full prior digests and row values. The new 100k failures are separately preserved in `shard*/mismatches.csv`.

## Reproducibility and actual tests

Linux x86-64 container, GNU g++ 14.2.0, glibc 2.41. Compile flags: `-std=c++20 -O3 -fno-fast-math -ffp-contract=off -Wall -Wextra -Werror`. All four 25,000-nonce shards exited zero. The four master seeds were 20261213–20261216, ten jobs per shard; each job uses nonces 0–2497 plus UINT32_MAX-1 and UINT32_MAX. All 256 low bytes occur per template. Cross-checking header strings found 52 distinct templates across rounds 1 and 2. All new results use the same scalar BLAKE3 and provisional FP64 mirror from round 1. The two underlying source files are carried forward for reproducibility; `lut_probe.cpp` changes its entry point to `lut_main` to permit inclusion. The certificate and exporter were recompiled after introducing the optional main guard. The exporter was smoke-tested on historical nonces 6–8: both transcripts matched one another and the three fixed historical digests. Python comparator syntax compilation passed, but the independent oracle execution was NOT performed.

```sh
g++ -std=c++20 -O3 -fno-fast-math -ffp-contract=off -Wall -Wextra -Werror fallback_probe.cpp -o fallback_probe
g++ -std=c++20 -O3 -fno-fast-math -ffp-contract=off -Wall -Wextra -Werror oracle_export.cpp -o oracle_export
./fallback_probe --fixture
for i in 0 1 2 3; do
  mkdir -p rerun/shard$i
  (cd rerun/shard$i && ../../fallback_probe $((20261213+i)) 2500 10 > summary.txt 2> run.log)
done
```

`combined.csv` and `tiered.json` summarize the four actual shard outputs. `run.log` and `exit.txt` preserve job completion and process exit status. No executables are distributed in this research package.

## Independent oracle gate: ready for network-enabled execution, not passed

Use the repository's existing independent `PPWDIG1` binary transcript oracle (see `tests/test_cuda_hoohash_digest.py` and `tools/gpu/CMakeLists.txt` in miner main snapshot `3dd7945840ee626a9cbde11051eef9e60e925937`). Build it with actual pinned Core `bc08108ceccd957c79040dc7fedc1d56d8d47f97` and OpenLibm `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`, strict flags, and review the actual compiler and linkage evidence. `compare_pinned_oracle.py` checks the two clean checkout SHAs, requires a nonempty build-evidence file, records hashes of that evidence and executables, checks all five fixed KATs, validates transcript length/magic/count and compares all 32 bytes of each independent oracle digest against both mirror and tiered result. The evidence file's existence does **not** establish that the executable is correctly linked; inspect it separately. Fail on any discrepancy, preserving the header, nonce and digest triplet. Run with a genuine independently built oracle, not the exporter or synthetic stub.

```sh
python compare_pinned_oracle.py --oracle /path/to/pinned-core-digest-oracle \
  --exporter ./oracle_export --core /path/to/PePe-core \
  --openlibm /path/to/openlibm --build-evidence /path/to/build-link-evidence.txt \
  --corpus shard0/corpus.csv shard1/corpus.csv shard2/corpus.csv shard3/corpus.csv \
  --report independent-parity.json
```

## Next research gate

1. Run independent oracle parity and repair any mirror/term-level discrepancy before claiming exactness. Keep system-libm and canonical results explicitly separate.
2. Expand to a frozen one-million-nonce corpus with historical, randomized, boundary-biased and adversarial cases. Include targeted selector threshold/wrap and row truncation fixtures; retain every mismatch and evaluate per-header heterogeneity. Do not tune on the final holdout.
3. Compare Q22 interval gating against Q28, Q24, and a row-local fallback architecture. Measure actual extra operations, registers, branch divergence and data placement on sm_86. Raw Q22 / Q28 comparison remains useful as a research baseline; no production default changes.
4. Implement opt-in CUDA experiments only after the oracle identity gate, preserving the strict FP64 and mandatory strict submission checks. Optimize common paths and measure effective accepted work; do not infer MH/s from CPU agreement or fallback fractions.

Sources: [Pinned Core HooHash](https://github.com/MattF42/PePe-core/blob/bc08108ceccd957c79040dc7fedc1d56d8d47f97/src/crypto/hoohash/hoohash.c), [pinned OpenLibm](https://github.com/JuliaMath/openlibm/tree/9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d), [miner oracle transcript test](https://github.com/edisontw/pepepow-miner/blob/3dd7945840ee626a9cbde11051eef9e60e925937/tests/test_cuda_hoohash_digest.py), [round 1 source baseline](https://github.com/edisontw/pepepow-miner/tree/3dd7945840ee626a9cbde11051eef9e60e925937). No third-party binary reverse engineering. Formal gates and distribution clearance are unchanged.
