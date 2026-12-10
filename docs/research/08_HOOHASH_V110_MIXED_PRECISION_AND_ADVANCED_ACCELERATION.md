# PEPEPOW Miner — Research 08
## HooHash V110 mixed precision and advanced acceleration

**Research snapshot:** 2026-12-10 (Asia/Taipei)  
**Repository:** https://github.com/edisontw/pepepow-miner  
**Intended repository path:** `docs/research/08_HOOHASH_V110_MIXED_PRECISION_AND_ADVANCED_ACCELERATION.md`  
**Status:** Source-grounded engineering research; experimental arithmetic and performance are not yet validated. This is a newly authored report, not recovery of the inaccessible earlier Deep Research artifact. No repository changes, builds, GPU runs, live pool requests, or binary reverse engineering were performed for this report.

### Evidence notation

- **VERIFIED SOURCE (VS):** directly inspected public or repository source, documentation, or existing evidence record. A historical result is not a newly reproduced result.
- **MATHEMATICALLY DERIVED (MD):** deduction from the identified source and stated assumptions.
- **EXPERIMENTALLY VERIFIED (EV):** previously documented experimental evidence, with scope explicitly specified. No new miner experiments in this report.
- **ENGINEERING HYPOTHESIS (EH):** proposed implementation or expected behavior requiring testing.
- **REQUIRES HARDWARE VALIDATION (HV):** cannot establish throughput or physical GPU correctness without device measurements.

## 1. Executive summary

**Recommendation:** start Research 08 now, but keep the current pinned strict FP64 path and canonical CPU verification intact. Establish a CPU instrumentation and differential-testing framework first, then pursue three complementary lines: (A) remove repeated exact work and exploit the small final-byte state; (B) replace the hot simple branch and accumulator with carefully scaled integer operations; (C) reduce the cost and warp divergence of the remaining nonlinear transforms. Do not make a uniform Q28 conversion of the whole algorithm.

The decisive observation is that HooHash V110 is a stateful reduction, not a conventional matrix-vector product. For each nonce, 4,096 cells are visited in fixed order. Each update modifies a fractional residue of the current row sum, selecting the next cell's nonlinear or simple path. The residue also crosses row boundaries. The nonlinear path consumes a potentially very large argument and includes sensitive argument reduction for trigonometric functions. However, the ordinary path is just a matrix-dependent term multiplied by a four-bit nibble. The final output observes only the low byte of the sum of two separately truncated row products. These facts create substantial opportunities for representation changes and job-local precomputation, but also make careless reordering dangerous. **[VS, MD]**

| Priority | Opportunity | Main reason | Status |
|---|---|---|---|
| P0 | Independent oracle, traces, branch counts, fixed corpus | No meaningful optimization without measuring actual branch and output sensitivity | VS/EH |
| P1 | Cache first BLAKE3 block CV, precompute scaled matrix, eliminate redundant residue calculations | Removes repeated work without intended arithmetic change | MD/HV |
| P1 | Skip zero-nibble transform while preserving state update | Eliminates expensive work whose contribution is zero | MD/HV |
| P1 | 64-bit Q28/Q24 accumulator plus precomputed per-cell simple coefficients or terms | Replaces repeated low-throughput FP64 operations | EH/HV |
| P1 | 32-bit modular Q22 or split-residue representation | Directly represents relevant 10 integer bits and fractional residue | EH/HV |
| P2 | Certified uncertainty detection with whole-nonce or checkpoint exact fallback | Potential to recover missed valid candidates while avoiding universal FP64 cost | EH/HV |
| P2 | Improve nonlinear range reduction and medium/high/ intermediate paths independently | May dominate after simple branch optimization | EH/HV |
| P2 | Divergence-aware compaction, kernel fusion, register tuning | Improves actual utilization; avoid queue overhead if not justified | EH/HV |
| P3 | Packed arithmetic, DP4A, tensor cores, multi-backend implementations | State dependency limits direct applicability; investigate only after profiling | EH/HV |

The owner-reported comparison motivating this work is roughly 2 MH/s for the existing miner versus 58 MH/s for a competing RTX 3060 miner, a 29-fold ratio if measured on identical work and with identical definitions. This is an **unverified owner observation**, not a measured baseline or competitor reproduction. The older repository localhost profiles report much smaller whole-session rates; they measure a different workload and cannot be substituted for a comparable current kernel rate. The 5/10/20/40/60 MH/s tiers are experiment milestones, never release promises.

A Q28 fractional quantum is 3.7253e-9. It can be useful for the moderate-magnitude row contribution and accumulator, but a signed 32-bit Q28 word only spans [-8,8). Even signed 64-bit Q28 spans approximately [-3.44e10,3.44e10), far below the maximum nonlinear input around 6.44e16. Multiple scales and modular state are therefore more plausible than a single fixed representation. The most valuable next experiment is a CPU sweep over fixed representations, with strict nonlinear evaluation retained and complete digest comparisons on independent headers.

## 2. Source snapshot and research boundaries

### 2.1 Directly inspected source

The GitHub connector resolved `main` during this research to **`af8c6a1d4e38412c7030262b3ef24ea65b38a146`**. The commit endpoint returned the SHA but no reliable commit-date field in the returned projection; do not infer its creation date from this report. Open PR search returned one item titled “Cover persistent IPC shutdown timeout escalation”, updated 2026-12-04 15:26:04Z; the search projection did not expose a usable PR number. The prior project handoff identifies PR #86, but this report does not independently confirm that number or exact head. Research 08 was absent at its intended path (404) during this audit. No repository writes were requested or made.

| Source | Pin or blob identity | What was inspected |
|---|---|---|
| [Miner main](https://github.com/edisontw/pepepow-miner/tree/af8c6a1d4e38412c7030262b3ef24ea65b38a146) | main SHA above | README, development status, architecture, research index/ledger |
| [CUDA digest stage](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/tools/gpu/cuda_hoohash_digest_stage.cu) | blob `f6c38967ce7a65c168812467d71fd1549185e8a5` | BLAKE3, preparation, matrix generation, cell loop, digest; lines 248–310 directly inspected |
| [FP64 diagnostic](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/tools/gpu/cuda_hoohash_fp64_diagnostic.cuh) | blob `461f18b3fae10f46c3a65ea593cf90f1a6d90e15` | OpenLibm exp translation, complex dispatch, safe transform, factor |
| [OpenLibm trig diagnostic](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/tools/gpu/cuda_openlibm_trig_diagnostic.cuh) | blob `1eb0b1cce0456e0d17864843896086c966336994` | multiword argument reduction, sin/cos, intermediate transform |
| [Core consensus source](https://github.com/MattF42/PePe-core/blob/bc08108ceccd957c79040dc7fedc1d56d8d47f97/src/crypto/hoohash/hoohash.c) | Core `bc08108ceccd957c79040dc7fedc1d56d8d47f97`, blob `7337a51806b6e4db87711cb8776332032c86724d` | full HooHash V110 C implementation |
| [Upstream HooHash license](https://github.com/HoosatNetwork/hoohash/blob/9634f11410a2d71be21086e813263fa007fb6810/LICENSE) | `9634f11410a2d71be21086e813263fa007fb6810` | MIT license at the revision named in the Core source |
| [OpenLibm pin](https://github.com/JuliaMath/openlibm/tree/9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94) | `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94` (0.8.7 per source audit) | pin in miner CMake and source comments; license text and audit |
| [GPU CMake](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/tools/gpu/CMakeLists.txt) | blob `134dfa1096fc8758f500373b2adb1d4c9a9d01a5` | fail-closed oracle and OpenLibm pin checks, stage test options |
| [Physical digest validation](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/docs/validation/cuda-hoohash-v110-full-digest-windows-rtx3060-2026-11-27.md) | blob `7c38c8dde4ce1d032421f0b320c16399ade60e82` | 10,005 full digest comparisons; physical RTX 3060 scope |
| [Development status](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/docs/DEVELOPMENT_STATUS.md) | blob `9b9362b9f434d829503194c4fc8f39499ffcc313` | persistent child, historical native tests and outstanding gates |
| [G0 source audit](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/docs/G0_SOURCE_AUDIT.md) | blob `c307e8fe6e3c00cf1012a86a2e7cbace3c9a8110` | license signals, OpenLibm and BLAKE3 provenance |
| [Research index](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/docs/research/README.md) and [ledger](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/docs/RESEARCH_LEDGER.md) | blobs `0385072e2dd32cafabb2c722d384dc1b80a537fd`, `997e2392a4840fac378d8b8ad3f2505e47ee5b2d` | research 01–07 inventory and integration conclusions; not all seven full documents were re-read |

Current exact CPU adapter implementation and every distribution artifact were not exhaustively inspected. Existing project documentation says the pinned Core/OpenLibm path is the independent oracle and that the persistent helper and parent both recheck candidates. Reconfirm the actual CPU adapter and candidate contracts before editing them.

### 2.2 Historical validation, not a new benchmark

**[EV, historical]** The 2026-11-27 Windows RTX 3060 report documents 10,000 comparisons and five fixed cases, full 32-byte agreement, including nonce 0, historical Explorer nonces 6–8, and `UINT32_MAX`. A subsequent corpus distributed 10,000 trials across four templates. The source also records native Windows toolchain caveats and strict compiler flags (`--fmad=false`, `--ftz=false`, `--prec-div=true`, `--prec-sqrt=true`). The December 2 development status records native CTest 14/14, CUDA CTest 9/9, and localhost one-shot/persistent loopbacks; a 600-second persistent session confirmed cache reuse and cleanup but found no candidate, so that session did not test candidate rechecks. Neither old report proves mixed-precision agreement, current speed, all hardware portability, or distribution approval.

### 2.3 Public implementations and limitations

| Implementation/source | Directly verified evidence | How to use |
|---|---|---|
| [Foztor release site](https://htn.foztor.net/) | Site provides downloadable CUDA/HIP/CPU miners and describes HTN V110; fetched page is a stale snapshot showing v1.4.22, not December v1.4.30.1 | Treat December Q28, FP64, VRAM and approximation statements supplied in brief as developer leads; do not infer proprietary implementation or claim fresh verification |
| [Foztor benchmark directory](https://htn-dl.foztor.net/benchmark/) | Could not access | Owner may supply authorized public benchmark output with device, version, workload and definitions |
| [ccminer-tpfuemp](https://github.com/tpfuemp/ccminer-tpfuemp) | Indexed public README identifies PEPEPOW HooHash V110 support | Direct algorithm directory and LICENSE fetch failed; no specific kernel, zero-skip implementation, speed, or license asserted; inspect exact revision and file headers in R08-A before adopting any code |
| [ccminer HooHash directory](https://github.com/tpfuemp/ccminer-tpfuemp/tree/master/algos/hoohash) | Inaccessible in this session | Independently derive skip, LUT and branch optimizations below; no code copied |
| [fkfc releases](https://github.com/hempy420/fkfc-miner-releases/releases/) | Inaccessible | Treat as candidate black-box public benchmark source only |
| [PePePow_multi-hashing](https://github.com/MattF42/PePePow_multi-hashing) | Not directly inspected in this session | Cross-check source, pins and consensus byte order during R08-A; it does not replace pinned Core |

This is a focused source audit, not a completed audit of all competitor code or current chain activation conditions. The controlling authority for this implementation is the exact pinned Core, with chain-version and target interpretation verified separately by existing protocol fixtures. Never disassemble closed-source miners, extract kernels, or copy code with ambiguous licensing.

## 3. Reconstructing the consensus computation

### 3.1 Header, hash, PRNG and matrix

**[VS]** Let the 80-byte Bitcoin-derived block header be `h`, with 32-bit little-endian nonce `n` at bytes 76..79. Define `h0` as the same header with these four bytes zeroed. For other lengths, `hoohashv110` emits 32 bytes of 0xff; the miner must reject malformed preimages before searching.

```
H  = BLAKE3(h, output_length=32)
S  = BLAKE3(h0, output_length=32)
M  = Matrix(S)
D  = reverse_bytes(BLAKE3(H XOR packed_row_bytes(M,H,n), 32))
```

`S` and `M` are invariant across a template with the same bytes 0..75. They change for any change in those bytes, including an altered merkle root or timestamp. A cached matrix key must bind all non-nonce bytes and algorithm version. A new target alone does not change the matrix, but submission eligibility still depends on the immutable job identity.

The reference labels its PRNG xoshiro256**, but its actual output function is `rotl(s0+s3,23)+s0`, with unsigned 64-bit wraparound. This resembles xoshiro256++ rather than the usual ** scrambler; follow the source, not the comment. Four little-endian 64-bit seed words initialize the state; each of 4,096 draws updates the state with XOR, shift by 17 and rotate by 45. Use the low 32 bits `u` of each draw:

```
M[i,j] = RN64(RN64(double(u)/double(2^32-1)) * 1000000.0)
```

Here `RN64` represents the reference's binary64 rounding at the indicated operation. Do not replace the division by multiplication with an independently rounded reciprocal without proof/testing. Matrix values are in [0,1e6]. Matrix storage is 32 KiB in FP64 or 16 KiB for raw uint32 draws. The PRNG is inherently sequential, but initialization is amortized over nonces.

### 3.2 Nonce-specific inputs and state

For each digest byte `H[k]`, derive `v[2k]=H[k]>>4`, `v[2k+1]=H[k]&15`. Convert eight groups of four bytes into big-endian unsigned words and XOR them into integer `X`. Equivalently, form a little-endian XOR and byte-swap once if bit-for-bit equivalent. `X` lies in [0,2^32−1]; `l=n&255` lies in [0,255]. Both integers convert exactly to FP64. The vector values range from 0 to 15. The matrix remains independent of these quantities.

Let `s` initially be zero. At each row, `P=0` but **do not reset `s`**. In row-major order:

```
if s <= binary64(0.02):
    x = RN64(RN64(RN64(M[i,j] * X) * v[j]) + l)
    t = RN64(RN64(SafeComplexTransform(x) * v[j]) * 1234.0)
else:
    t = RN64(RN64(M[i,j] * binary64(0.0001)) * v[j])
P = RN64(P + t)
s = frac(P / 1024.0)      # reference: quotient minus floor(quotient)
```

At the end of row `i`, let `U[i] = trunc_uint64(P)`. The 32 output bytes are `b[k] = (U[2k] + U[2k+1]) & 255`, then `H XOR b` goes to the last BLAKE3. The reference reverses the 32 output bytes once. Integer truncation occurs **before** summing the rows. Replacing it by `trunc(P_even+P_odd)` changes outputs whenever the fractional parts carry an integer. Target byte-order comparisons require the existing canonical target fixtures.

### 3.3 Complex branch and nonlinear sub-branches

**[VS]** The exact reference first calculates `a=x*binary64(1e-6)`; `f1=frac(a/8)`, `f2=frac(a/4)`. The source duplicates the scaling expression; identical common subexpressions may be cached if the evaluation type and rounding stay identical. Select a family with `f1<0.33`, else `f1<0.66`, else high. Select the argument `z` by four `f2` thresholds:

| f2 region | Adjusted argument z | Operations |
|---|---|---|
| [0,.25) | x + (1+f2) | add adjustment, add |
| [.25,.5) | x − (1+f2) | add adjustment, subtract |
| [.5,.75) | x × (1+f2) | add adjustment, multiply |
| [.75,1) | x / (1+f2) | add adjustment, divide |

| Family | Definition | Output envelope (real arithmetic) | Sensitivity |
|---|---|---|---|
| Medium | exp(sin(z)+cos(z)) | [exp(−sqrt(2)), exp(sqrt(2))] ≈ [0.2431,4.1133] | large-angle phase; exponential amplification bounded on this interval |
| Intermediate | 0 if abs(z−π/2)<1e−9 or abs(z−3π/2)<1e−9; else sin(z)^2 | [0,1] | two explicit discontinuities; preserve literal thresholds and source rounding |
| High | 1/sqrt(abs(z)+1) | (0,1] | denominator always ≥1; stable for large magnitude; conversion and cancellation near zero must be checked |

The intermediate special case is a source-defined discontinuity even though `sin(z)^2` itself has no singularity there. Do not remove it as a mathematical cleanup. The safe wrapper calls the transform once, checks NaN/Inf, reduces input by 0.1 in a loop and increments a rounds counter; **the shown Core code does not recompute transformedValue inside that loop**. Preserve this oddity in the strict path, do not repair consensus. For valid finite inputs, the mathematical envelopes indicate finite results; prove that property against actual implementation/range before removing exceptional checks. Until then treat any nonfinite or overflow as an uncertainty condition requiring strict handling, not silent zeroing.

### 3.4 Operation counts and data dependencies

Let `C` be the number of complex-branch cells; `C_M,C_I,C_H` partition it. Let `Z_C` count complex cells with zero nibble. `C` is not measured here and is not necessarily 2% of 4096. First cell always enters the complex branch; recurrence and repeated zero nibbles correlate state. `f2=frac(2 f1)` causes family/adjustment choices to correlate as well. Empirical profiling must count these conditional frequencies.

| Stage | Count per nonce after job caching | Source dependencies | Candidate treatment |
|---|---:|---|---|
| First BLAKE3 | 2 compression calls currently; 1 after valid first-block CV reuse | 80-byte header, nonce | exact INT32 ARX |
| Masked seed + PRNG matrix | amortized 2 compressions + 4096 draws per template | masked header | cache, retain strict matrix values |
| Nibbles/XOR | 64 nibbles, 8 word loads, 7 XORs | first digest | exact integer; pack nibbles |
| Simple branch | 4096−C cells, 2 FP64 multiplications per cell as written | matrix and nibble | precompute first multiply/terms; fixed point |
| Complex input and output | C cells, 2 input multiplies, 1 add, 2 output multiplies each | matrix, X, nibble, low nonce byte | zero skip, retain input precision, approximate output only after analysis |
| Complex factor/argument | C cells, scaled fractional factors, floors, comparisons and one adjustment | nonlinear input | share scaled value, derive factor2, safe bit operations |
| Transcendentals | medium: sin+cos+exp; intermediate: sin twice in source expression (may be CSE), high: sqrt+division; subtract/add checks | adjusted argument, family | retain pinned trig initially; evaluate alternatives separately |
| State update | 4096 adds, 4096 residue updates and next-cell branch checks (last state unused after final cell) | previous P and current contribution | residue comparison/representation; eliminate final unused factor |
| Row integer conversion | 64 truncations, 32 additions and low-byte masks | ordered row sums | exact bit extraction; modular representation if certified |
| Last BLAKE3 | 1 compression | 32 mixed bytes | exact integer ARX; final reversal once |

Note: operation counts are algorithm-level expressions, not PTX/SASS instruction counts. Compiler CSE, inlining, predication, software div/rem and argument reduction can substantially change hardware counts. Measure instructions in context. No measured branch-frequency distribution is available in this report.

## 4. Numerical ranges and precision analysis

### 4.1 Bounds (conditional on valid finite reference behavior)

**[MD]** `M≤1e6`, `X≤4294967295`, `v≤15`, `l≤255` imply the mathematical input envelope `x≤6.442450942500026e16`; add a conservative floating rounding allowance (for example use `x<6.45e16` for instrumentation, not as a formally certified bound). The adjusted argument satisfies `abs(z)<1.13e17` since the largest multiplying adjustment is below 1.75. Binary64 spacing near 6.44e16 is 8; FP32 spacing there is approximately 2^32. Reduced precision before sine/cosine can therefore radically alter phase even if relative error looks small.

A simple cell contributes no more than 1500 in real arithmetic. A complex cell is bounded by `15*1234*exp(sqrt(2)) ≈ 76136.265`; taking all 64 cells at the latter envelope gives a row sum ≈4,872,720.929. Use conservative implementation guard `0≤P<4.9e6` subject to finite-path proof; at that magnitude binary64 ULP is about 9.313e-10. For 32-bit FP32 a row sum near 4.9e6 has ULP 0.5, too coarse for reliable per-row integer boundaries. Much smaller sums are still not automatically safe. No negative contributions are expected for finite ordinary inputs. Use explicit guard/fallback for invalid values rather than relying on unsigned overflow.

The residue relevant to the branch is `R=P mod 1024` in [0,1024), with condition `R≤1024*binary64(0.02)` (approximately 20.48). Scaling by 2^10 is exact for finite values in this domain. A row's final contribution needs only `floor(P) mod 256`. Because 1024 is a multiple of 256, **in real or exact fixed-point arithmetic, both state consumers can be represented by a row residue modulo 1024**. That does *not* establish equivalence to rounded binary64 accumulation: the absolute row sum affects binary64 rounding granularity. This is a central distinction between a promising approximate engine and a proof of exactness.

### 4.2 Fixed-point encoding table

Define Qf as a stored integer `q` representing `q*2^-f`. Use round-to-nearest ties-to-even (RNE) initially and test toward-zero separately. For signed W-bit storage, range is `[-2^(W−1−f), 2^(W−1−f)−2^-f]`; unsigned is `[0,2^(W−f)−2^-f]`. Table lists positive exclusive signed limits and maximum cumulative quantization error for 64 independently rounded contributions assuming exact fixed-point addition and identical branch decisions. It does not bound nonlinear input errors, FP64 oracle rounding, or propagated branch disagreement.

| f | Quantum | Signed 32 upper | Signed 64 upper | 64-term RNE error bound |
|---:|---:|---:|---:|---:|
| 12 | 2.4414e-4 | 524288 | 2.2518e15 | 7.8125e-3 |
| 16 | 1.5259e-5 | 32768 | 1.4074e14 | 4.8828e-4 |
| 20 | 9.5367e-7 | 2048 | 8.7961e12 | 3.0518e-5 |
| 24 | 5.9605e-8 | 128 | 5.4976e11 | 1.9073e-6 |
| 26 | 1.4901e-8 | 32 | 1.3744e11 | 4.7684e-7 |
| 28 | 3.7253e-9 | 8 | 3.4360e10 | 1.1921e-7 |
| 30 | 9.3132e-10 | 2 | 8.5899e9 | 2.9802e-8 |
| 32 | 2.3283e-10 | 0.5 | 2.1475e9 | 7.4506e-9 |

To quantify rounding uncertainty conservatively, for a reference row with at most 64 additions use a local binary64 rounding envelope `γ_k Σ|t|`, where `γ_k=k*u/(1−k*u)` and `u=2^-53` for normal binary64. If every term is independently quantized to within ε_i of the reference rounded term, a first-order conservative bound is `E≤Σ ε_i + γ_64 Σ|t_ref|`. A fully certified implementation must propagate outward-rounded bounds for each operation, include all source approximations and handle branch discontinuities. This table is not a measured digest-accuracy claim. At Q32 the reference's own summation rounding may exceed the nominal term quantization bound; increasing f cannot remove semantic differences from a changed accumulation order.

### 4.3 Representation by stage

| Quantity | Range | Candidate representations | Required care |
|---|---|---|---|
| PRNG u | uint32 | exact uint32 | keep reference normalization rounding when converting |
| M | 0..1e6 | FP64, raw uint32, unsigned Q12 in 32 bits | Q12 covers full range but error multiplied by X*v can be enormous in complex input; do not replace strict M there |
| A=RN64(M*0.0001) | 0..100 | FP64 or unsigned Q24/Q25 in uint32 | Q25 upper 128; use wider or modular multiplication by v |
| simple t | 0..1500 | uint32 Q20/Q21; 64-bit Q28; precomputed rounded t | unsigned Q21 upper 2048; cannot fit uint32 Q28; fixed coefficient error multiplied by v |
| X, v, l | uint32, nibble, byte | exact INT32/packed | branch input uses X exactly |
| x, z | up to 1.13e17 | FP64 or exact multiword reconstruction of FP64 rounding | 64-bit Q28 impossible; FP32 before trig unsafe |
| f1,f2 | [0,1) | FP64 or exact extraction of binary fraction; Q30/32 locally | compare source thresholds and preserve source-rounded `a` |
| sin,cos,exp,rsqrt outputs | bounded, nonnegative family result | FP64, FP32 after accurate range reduction, Q formats, polynomial with certified bounds | expensive conversions and contribution amplification by ≤18510 |
| complex t | up to 76137 | uint32 Q15; signed/unsigned 64-bit Q28 | unsigned Q15 upper 131072; Q15 quantization potentially too coarse; quantize output separately |
| P | <4.9e6 | FP64, signed/unsigned 64-bit Q12..Q32; split integer/fraction | signed 32-bit even Q12 cannot store full row; avoid saturation |
| residue R | [0,1024) | uint32 Q22 modular (2^32), 64-bit Q28 modular (2^38), split words | exact modulo for fixed-point algorithm, not automatically reference rounding |
| output U mod256 | 0..255 | uint8/uint32 | certify truncation independently for each row |

Unsigned 32-bit modular Q22 is particularly attractive: a wrapping uint32 add implements modulo 1024 in fixed-point units, the high 10 bits encode the integer part, the low 22 fractional bits encode the fraction. A simple contribution up to 1500 may itself wrap when encoded modulo 1024; this is correct for the modular fixed-point model. Compute its integer encoding in a sufficiently wide temporary or precompute it, then explicitly reduce. `v*coefficient` can use low-word multiply, since modulo 2^32 commutes with multiplication; the coefficient quantization error scales with `v` and must be included. Never depend on signed C++ overflow. The branch comparator uses an integer threshold constructed from the reference `0.02*1024`, rounded downward at the chosen scale; for integer residues the `<= floor(threshold*scale)` test is exact relative to that fixed-point model. The final integer-byte extraction is `(R_q >> f) & 255` for each row. Reset `R_q=0` only when entering a row, not the incoming branch flag.

Q28 modulo 1024 requires 38 bits, so 64-bit arithmetic or a low32 plus upper6-bit word is natural. Q22 has 64-term RNE term error bound 7.6294e-6. Test whether its greater throughput outweighs lower parity. Split Q28 residues (integer part plus fraction) may allow cheap INT32 add/carry and mask but add instruction/branch complexity. Confirm SASS; CUDA 64-bit integer multiplication is generally lowered into multiple machine instructions. A per-cell conversion from FP64 to int may defeat the intended speedup, so move simple-term conversion into job preparation.

### 4.4 Comparing arithmetic families

| Family | Strength | Failure mode / decision |
|---|---|---|
| Strict FP64 | Reference semantics and existing corpus evidence | Slow consumer FP64/transcendentals; keep unchanged |
| FP32 everywhere | Fast, simple | large argument phase loss; accumulation boundary error; reject as production strategy |
| FP32 + FP64 | Keep x/z and sensitive sums FP64, approximate selected bounded outputs | conversions, wrong phase if range reduction occurs after cast, possible digest loss; sweep |
| FP32 + fixed-point | Approximate bounded nonlinear output, integer accumulation | error amplification and branch flips; lower cost only if conversion not dominant |
| FP64 + Q28 | High fractional precision of bounded terms with strict nonlinear input | 64-bit arithmetic cost, reference rounding mismatch, nonuniform error; first benchmark candidate |
| FP64 + Q24/Q22/Q20 | Potential INT32 residue hot loop | increasingly frequent boundary ambiguity; require recall and fallback metrics |
| Adaptive scales | Scale selected per stage or checkpoint, not per-cell branch unless justified | metadata/conversion and proof complexity; test fixed per-stage scales first |
| Compensated summation | Reduces mathematical rounding error | changes the specified sequential FP64 sum; not automatically exact; use as analysis aid or candidate |
| Interval arithmetic | Can certify branches and final truncations | overhead, dependency overestimation; track compact bounds and fall back |
| Exact integer/rational | Enables provable modular algebra, exact nibble multiplication | cannot replace reference-rounded FP64 operation sequence blindly; arbitrary-precision rationals are analysis tools, not plausible hot loop |

## 5. How an independent engineer discovers Q28

**[EH]** The reproducible discovery route is not to guess a competitor's internal code. First classify operations by ranges and output observability. Instrument the pinned reference for every cell on a small corpus, recording `(header_id, nonce, row, col, branch, family, f1, f2, x, z, term, P, sw)`. Count expensive paths and zero nibble occurrences conditioned on branch. Profile a strict CUDA kernel using Nsight. Next, substitute quantization only at clearly defined boundaries, beginning with simple terms/row accumulation and leaving x and all nonlinear operations unchanged. Sweep f and rounding independently, logging the first divergent branch or output byte. Test on new headers rather than selecting f using the same corpus later used for the accuracy claim. Finally compile a CUDA version of each viable candidate, inspect instruction mix/register count and compare wall-clock throughput and recall.

Why Q28 could emerge: for modest row terms, fractional precision around 1e−9 limits branch and truncation ambiguity, while the dominant arithmetic can move off a weak FP64 datapath. Its effectiveness depends on *where* it is used, not just the number 28. It might be excessive for a high-branch output already much smaller than a quantization unit, insufficient if applied to the original matrix before a large nonlinear multiplication, and slower than Q22 if a 32-bit modular representation can achieve acceptable recall. There is no evidence here that Foztor uses signed64, modulo Q22, a particular rounding convention, or any of the proposed algorithms.

## 6. Exact optimization opportunities

### 6.1 Source-order-preserving arithmetic elimination

**[MD; proof obligations still required before promoting to exact]**

1. Cache the strict `A[i,j]=RN64(M[i,j]*0.0001)` once per job; the simple branch then performs the remaining multiply by `v` with the original rounding. Do not reassociate to `M*(v*0.0001)` or replace it by exact real arithmetic. Cache the full rounded `T[i,j,v]=RN64(A[i,j]*v)` if memory economics justify it. This preserves term values if computed in the same format and rounding, and avoids one or both per-cell multiplies.
2. Skip the expensive complex evaluation for `v=0` **only after establishing finite behavior**: the term is zero, but the factor of the current row must still be updated. At the first column of a new row, the incoming `s` can belong to the previous row and must not be carried unchanged after the zero contribution. Record a test explicitly crossing that boundary. For an ordinary zero-nibble cell, the same state rule applies. A nonfinite term times zero is not automatically zero; strict guards/proof are necessary.
3. `f2=frac(2*f1)` in the finite positive domain follows from exact scaling by powers of two: `a/4=2*(a/8)`, and the fractional extraction is exact under the relevant subtraction conditions. Use `f1` from the reference-rounded `a`; verify boundary values and exponent conditions before changing the strict implementation. The four quarter regions of f2 correspond to eighth regions of f1 folded twice. Family cutoffs .33/.66 do not align with those eighths. Do not assume independent factor distribution.
4. `P/1024−floor(P/1024)` may be replaced by extracting the low exponent-aligned significand bits of positive finite binary64 P, or comparing `P`'s exact modulo-1024 residue to the appropriately scaled FP64 threshold. A branch-only predicate need not materialize `sw` when the next cell merely consumes its threshold comparison. The last cell's factor is dead after the final row. The incoming flag at the next row must be preserved, and any diagnostic trace semantics must be specified. Compiler may already remove some work; inspect generated code.
5. Output integer low byte can be extracted without full unsigned64 conversion if the positive finite bound is established. `__double2uint_rz` is sufficient for the stated row envelope; mask before combining or use equivalent unsigned wraparound. A float-to-uint32 conversion that differs in behavior at invalid values is not a valid fallback; guard and maintain strict path.
6. Use exact integer bit operations for nibbles, XOR, byte swaps, target checks and nonce bounds. Do not change endian order. Test BLAKE3 preimage and final output explicitly.
7. CSE for repeated sin expression and duplicate scaled expressions is valid only when rounding/results and observable exception behavior match the pinned reference. The existing CUDA translation already computes shared sine/cosine; distinguish present optimizations from new ones.

### 6.2 Precomputation, cache sizing and break-even

| Table | Approximate bytes per template | Benefit | Limitation |
|---|---:|---|---|
| Raw strict FP64 matrix M | 4096*8 = 32 KiB | retained for complex branch | already present |
| FP64 A | 32 KiB additional | removes one simple multiply | cache pressure; M+A exactly 64 KiB, leaving no spare user constant space |
| Strict FP64 T for all 16 v | 512 KiB additional | removes both simple multiplies | per-thread v differs, divergent lookup addresses; L2/locality vs arithmetic |
| Q coefficient uint32 | 16 KiB | cheap integer multiply/add | approximates coefficient, error scales by v |
| Q term uint32 table | 256 KiB | no multiply in hot loop, precise per-term quantization | more data traffic; modulo Q22 possible |
| Q term uint64 table | 512 KiB | high precision bounded terms | larger loads/register pressure |
| Low nonce byte table | 256 entries of tiny constants/flags | limited: nonce low byte itself cheap | x depends on M, X, v as well; no full nonlinear LUT indexed solely by low nonce byte |
| x=low nonce byte when X=0 | 256 transform values (with caveats) | special exact cases | X=0 not guaranteed common; retain precise rounding, source family/argument |

At a fixed cell, all lanes in a converged warp load the same matrix coefficient, favoring broadcast or cache reuse. A full nibble LUT may scatter accesses across 16 addresses and undermine constant-memory broadcast. Test read-only global/L2, shared tiles, and constant memory for small broadcastable coefficient tables. A single matrix should not occupy 32 KiB per thread. For resident shared tables, include occupancy loss and bank conflicts. Compute break-even from *measured* costs: if extra initialization is ΔI seconds and per-nonce saving is Δt seconds (under same batch conditions), `N_break=ceil(ΔI/Δt)`, only if Δt>0. Example, an assumed 0.5 ms setup and 20 ns saving yields 25,000 nonces; not a measured result. Compare realistic template lifetimes including reconnect, job transition, and extranonce changes. Persistent cache invalidation must bind all 76 fixed header bytes, engine schema, device, and generation.

### 6.3 Branch optimization without changing state order

A conventional dot product, row-level parallel reduction, or independent row execution is not equivalent. Complex decision for cell k depends on residue from k−1, including the last cell of the preceding row. A speculative simple run can be screened with prefix residues: if each intermediate state can be certified simple (and ordered FP64 rounding preserved for exact mode), advance in a block; otherwise restart at the earliest uncertain boundary. Prefix sums from an integer modular model are attractive for approximate/exact-certified paths, but cannot ignore per-add reference rounding. Precomputed simple coefficient for each cell is independent of state; precomputing all complex values is not feasible because X and nonce vary.

For a warp with independent complex probability p=0.02 as a toy model, `Pr(any complex lane)=1−(1−p)^32≈0.476`; expected active lanes in a complex subpath conditional on any are only about 1.34. Real branches are correlated and p is unknown, so this is a divergence illustration only. Profile active masks and conditional distributions. Compare predication vs branching for inexpensive checks, zero-nibble skip, separate nonlinear subpaths, and wavefront compaction. Work queues must store row/column, branch state, partial row sum, error bounds, H/X/nonce and generation, and must restore exact state without racing. At 4096 cells/nonce, per-cell queueing is likely too expensive; test chunk-level compaction at expensive transitions. Grouping by family may reduce divergence but increase global traffic and register lifetimes. Do not speculate that a persistent kernel necessarily improves throughput: the current *persistent process* is a different concept and already amortizes lifecycle cost.

## 7. Approximation research and certified fallback

### 7.1 Sensitivity of nonlinear operations

**[MD]** The principal hazard is the input argument, not only the output precision. For medium `g(z)=exp(sin z+cos z)`, `|g'|≤sqrt(2)*exp(sqrt(2))≈5.82`. Intermediate derivative of `sin²(z)` is `sin(2z)` with magnitude ≤1 away from the explicit zero-return boundaries. High branch `g(z)=(|z|+1)^−1/2` has absolute derivative at most 1/2 away from zero and becomes extremely small for large z. A nonlinear result error ε can be amplified by `v*1234≤18510` before adding to P. An FP32 bounded function output error on the order of 1e−7 can become an absolute term error ~0.002 even with perfectly preserved input phase. This is material near integer/residue boundaries.

The family and argument thresholds are discontinuous decisions. Small differences in `a` can cross wraparound or cutoffs .33/.66/.25/.5/.75; the changed family can yield order-one differences in transform output. The next-cell threshold 20.48 and final row integer boundaries create further discontinuities. Comparing mean relative error is insufficient; record the earliest threshold crossing. Derivative bounds apply within the same branch, not across these discontinuities.

### 7.2 Ranked approximate nonlinear methods

| Method | Potential | Principal limitation | Priority |
|---|---|---|---|
| Keep full FP64 x/z and source range reduction; approximate only reduced sin/cos polynomial | preserves phase better, FP32/SFU or fixed-point work after reduction | range reduction may dominate; bound error relative to pinned OpenLibm | P2 |
| High-family reciprocal sqrt in FP32 after safe scaling, with FP64 or integer refinement when needed | smooth branch; relative error small for large magnitude | exact source `sqrt` then division rounding, tiny terms, conversion and threshold effects | P1 after simple path |
| Piecewise minimax / rational approximation on bounded reduced interval | low degree, FMA/INT instructions; explicit max error | must verify coefficients, evaluate rounding bound and avoid unsafe reassociation | P2 |
| LUT + interpolation on reduced angle | small bounded table, tunable error and bandwidth | memory divergence; approximate error; accurate phase reduction still required | P2 |
| Approximate exp of bounded sin+cos | domain [−sqrt2,sqrt2], small polynomial or base-2 SFU | errors of two trig values propagate; certification requires reference rounding bound | P2 |
| Full FP32 argument and fast sin/cos | cheap but phase destroyed for large inputs | likely severe digest mismatch; diagnostic only, not initial deployment | reject for production without evidence |
| CORDIC | fixed-point rotation with explicit iterations | serial dependency and many shifts/adds; may lose to polynomial/SFU on GPU | P3 |
| Large-input integer Payne–Hanek-style reduction | potential better use of INT32 mul.hi/carries | multiword precision, large constants, exact reference correspondence; not trivial | P2/P3 |

At |z| near 1e17, preserving absolute phase error below 1e−8 requires on the order of log2(1e25)≈84 bits of effective range-reduction precision under a simple product-error model. Exact required bits depend on the chosen algorithm, argument rounding and boundary cases. The existing diagnostic implements a multiword OpenLibm reduction using a table of 2/π. Ordinary FP32 `sinf(float(z))` is not a substitute. A reduced angle computed accurately in FP64 or multiword integer arithmetic can then be passed to a bounded approximation if its error is tracked. Use minimax/Remez or interval-verified coefficients (e.g. MPFR/Sollya as development tools), and validate against pinned OpenLibm, not solely a high-precision ideal mathematical function. No coefficients are proposed as production constants until bounds and licensing are recorded.

### 7.3 Speculation with uncertainty and fallback

Two distinct modes:

- **Approximate search**: compute cheap digest, strictly recompute every candidate before submission. Some valid nonces may be missed. It is safe for network acceptance only if canonical target and job checks are mandatory; it is not an exact solver.
- **Certified hybrid search**: maintain an enclosure of each reference state, including reference term rounding and accumulated error. When a branch or final output cannot be certified, replay strict computation from a valid checkpoint or entire nonce. Only a mathematically justified enclosure and correct implementation can support a claim of exactness. Empirical agreement alone is insufficient.

For each row, maintain approximate P (or modular residue plus error and sufficient metadata) and error radius E. Before choosing next branch, determine the set of possible residues of `[P−E,P+E] mod 1024`. If it straddles zero or the branch cutoff, treat the branch as uncertain unless all possible residues map to the same predicate. Before outputting row byte, require the interval to map to one floor integer or prove all possible floor integers yield the same byte (the latter usually fails). If uncertain, exact fallback. At a row boundary, carry the certified branch decision or reconstruct exact preceding state; a checkpoint must contain enough reference state to restart correctly, not merely approximate residue. Do not incorrectly continue after discovering an earlier uncertain decision. At a new row the accumulator itself is zero, allowing a useful checkpoint if the incoming flag is already certified.

```
for nonce in batch:
    H, X, v, low = exact_first_pass(nonce)
    incoming = known_complex
    for row in range(64):
        state = initialize_with_certified_incoming(incoming)
        for col in range(64):
            if not certify_predicate(state):
                replay_strict_from_valid_checkpoint_or_full_nonce()
                break
            term, error = candidate_term_and_reference_enclosure(...)
            state = update_with_outward_error_bound(state, term, error)
        if not certify_truncated_row_byte(state):
            replay_strict_from_valid_checkpoint_or_full_nonce()
            break
        incoming = certified_last_cell_predicate(state)
    final = exact_blake3_of_certified_bytes_or_strict_digest()
```

For an approximate Q engine without certified enclosures, add conservative empirical guards around state thresholds and row floors, report the guard widths and observed miss rate, and explicitly label as approximate. Do not call heuristics mathematical proof. A fast path with cheap integer guard bands and occasional strict recomputation is a more realistic first prototype than full interval arithmetic at every cell. If fallback fraction f is large, the approach may be slower than strict. Measure it independently on development and holdout corpora; record causes (branch, wrap, row truncation, overflow, nonlinear family, range reduction). Avoid assuming a candidate with a numerically close intermediate is near the target after BLAKE3.

## 8. GPU architecture and implementation strategy

### 8.1 RTX 3060 and architecture portability

**[VS]** NVIDIA's compute capability and arithmetic throughput tables distinguish consumer and HPC devices. GeForce RTX 3060 has 3,584 CUDA cores, published boost ~1.78 GHz, and compute capability 8.6. On sm_86 the guide lists 128 FP32 and 2 FP64 arithmetic results per SM per clock for add/mul/FMA, a 64:1 ratio; published 32-bit integer multiply/shift/logical results typically up to 64 per SM per clock for the relevant native classes, with operation-specific caveats. A 64-bit multiply/divide or library transcendental is not one guaranteed native machine instruction. Results per clock are not latency, and shared datapaths cannot all simultaneously attain peak.

| Architecture | Relevant devices / SM | Research implications |
|---|---|---|
| Pascal | GP104/106 sm_61 consumer, GP100 sm_60 HPC | consumer FP64 commonly limited (1/32 class), P100 has much stronger FP64 (1/2 class); dp4a available on sm_61; tune against actual device/toolkit support |
| Turing | sm_75, e.g. RTX 2060 | FP32:FP64 32:1 class, concurrent integer and FP32 datapaths; mixed arithmetic may help; CUDA toolkit support must be checked |
| Ampere GA10x | sm_86, RTX 3060 primary | 64:1 class; strong incentive to remove FP64 simple loop; register pressure and conversions matter |
| Ampere GA100 | sm_80, A100 | 2:1 class; exact FP64 may be comparatively competitive; do not extrapolate RTX 3060 speedups |
| Ada | sm_89, RTX 40 | 64:1 class, larger cache on many devices; retune LUT placement and blocks |
| Hopper | sm_90, H100 | 2:1 class and HPC features; different cost model |
| Blackwell | datacenter sm_10x vs consumer sm_12x | distinct FP64 and integer throughput; consult exact SKU/SM table and test; no generic Blackwell speed claim |

The architecture table describes design classes, not guaranteed user-device specs. Verify exact driver/toolkit support, clock, SM count, memory configuration and power limits. NVIDIA current guide and historical CUDA 12.x guide are linked in References. Avoid introducing a minimum GPU architecture beyond current project support without a decision.

### 8.2 A throughput budget, not a benchmark

**[MD]** Using the published 3,584 CUDA cores and 128 FP32 lanes per sm_86 SM gives **28 SMs**. Assume 28 SMs, boost 1.78 GHz, and nominal 64 relevant INT32 results/cycle and 2 FP64 results/cycle. This yields ~3.19e12 INT32 and ~9.97e10 FP64 scalar results/s under an idealized peak model. Check actual SM count via device properties; this calculation assumes the published 3584-core model. Each nonce requires 4096 cell updates even if exact work is reduced. The budget ignores BLAKE3, loads, divergence, dependencies, verification and launch overhead, so actual available results per cell are lower.

| Tier (MH/s) | Cells/s (billions) | Ideal INT32 results/cell | Ideal FP64 results/cell |
|---:|---:|---:|---:|
| 2 | 8.192 | 389.4 | 12.17 |
| 5 | 20.480 | 155.8 | 4.87 |
| 10 | 40.960 | 77.9 | 2.43 |
| 20 | 81.920 | 38.9 | 1.22 |
| 40 | 163.840 | 19.5 | 0.61 |
| 60 | 245.760 | 13.0 | 0.41 |

This gives an important sanity check: at 60 MH/s, even one FP64 operation on every cell exceeds the ideal FP64 budget. If complex fraction p were 2%, the total FP64 budget would be about 20 ideal scalar FP64 results per complex cell (0.4056/0.02), before accounting for other FP64 operations. Large-argument trig will likely require more than that; either its effective frequency/cost must be lower, the implementation must exploit stronger simplifications, or the throughput tier is unattainable with that design. No actual p or device instruction distribution has been measured. A reported 58 MH/s should be audited for raw search count versus accepted-work rate, exact header format, solver version, actual hardware, overclock, and accepted-candidate behavior. It is a motivation, not proof of a 60 MH/s path.

### 8.3 Kernel architecture

The pinned CUDA source currently uses `prepareHashInputs`, `generateMatrix`, `calculateDigests` (one thread per nonce, serial cell loop), and target collection. Existing resource/cache and persistent helper contracts should remain. Introduce separate experimental kernels and keep strict compiled path intact:

```
Job immutable snapshot -> exact CV and strict matrix
                       -> optional Q coefficient/term tables
Nonce batches -> exact BLAKE3 first pass -> experimental ordered reduction
             -> [optional strict uncertainty replay] -> exact final BLAKE3
             -> target candidate queue -> canonical CPU full digest + target check
             -> generation/job fence -> existing Stratum submit path
```

Start with a one-thread-per-nonce mixed kernel, preserving layout and batching so arithmetic changes can be isolated. Use two variants: precomputed A/T + strict FP64, and integer simple loop with unchanged complex input. Compare Q64 accumulator and 32-bit modular loop. Keep the nibble vector packed in registers if feasible; inspect local memory spills rather than assuming register placement. Use matrix coefficient broadcast where warp lanes follow same cell index. Try unroll factors 1/2/4/8, block sizes 64/128/256 (not all combinations blindly), and more than one nonce per thread only if register pressure allows. Independent nonces provide instruction-level parallelism, but duplicating P/H/state can reduce occupancy. One-thread-per-nonce avoids difficult cross-lane dependencies; subgroup-cooperative implementations are later experiments.

Inspect generated PTX and SASS: `mul.lo.u32`, `mul.hi.u32`, `mul.wide.u32`, `mad.lo`, carry and shifts can support multiword fixed point. Prefer unsigned low-word arithmetic when modular reduction is intended. `mul.wide` plus high-bit extraction may replace generic division by scale; define shift/round semantics explicitly and avoid signed UB, shifting by width, or overflowing intermediate. A 64×64 full product may need 128-bit intermediate or multiword operations; do not write naive `a*b >> f` with overflowing uint64 if full product is required. Precompute coefficients/terms where possible. Benchmark actual SASS and dependencies rather than counting PTX pseudo-instructions.

Consider fusion of first-pass hashing, reduction, final hashing and target check to avoid 32-byte intermediate global buffers and whole-batch output; however large trig code and BLAKE3 states can increase register pressure/spills. Keep offline full-digest mode for comparison even if mining mode emits only candidate nonces. Compare separate kernels with fused variants; avoid breaking bounded batches and cooperative cancellation. Use CUDA streams/graphs only when launch or transfer cost is measured as important. Never treat persistent-process mode as a reason to implement an uninterruptible persistent kernel.

### 8.4 Tensor cores, DP4A, packed arithmetic

HooHash is not a straightforward GEMV. Tensor cores assume regular matrix multiply-accumulate; DP4A combines four packed 8-bit products into one int32 accumulator. Here each cell's selection depends on the previous residue. Computing a full row dot product loses decisions; INT8 quantization also lacks needed precision. Both are therefore **not primary accelerators**. Potential use exists only for certified runs where all intervening decisions are known simple and the required prefix states are preserved, or for independent precomputation across templates/nonces with a demonstrated useful layout. Even then, building/scanning prefix values may cost more than scalar integer arithmetic. DP4A could support a carefully proved limb decomposition or small polynomial evaluation, but measure packing/unpacking. Tensor Cores could be tested for batched independent LUT construction only if numeric equivalence and amortization justify them. Do not use theoretical tensor FLOPS as mining-rate predictor.

### 8.5 Profiling procedure

Start offline, fixed header and nonce range, release flags, same source SHA and device. Example commands (adapt executable/arguments to actual tool help; illustrative, not executed):

```sh
nvidia-smi --query-gpu=name,driver_version,clocks.sm,power.draw,memory.used --format=csv -l 1
nvcc --version
cuobjdump --dump-sass path/to/cuda-helper > sass.txt
ncu --list-sections
ncu --section SpeedOfLight --section Occupancy --section SchedulerStats \
    --section WarpStateStats --section SourceCounters \
    --section MemoryWorkloadAnalysis path/to/cuda-helper [offline arguments]
nsys profile --trace=cuda,nvtx,osrt -o r08-profile path/to/cuda-helper [offline arguments]
```

Verify current section names, permissions, metric availability and overhead. Run profiling separately from timing (replay can distort wall time). Record ptxas register count, stack frame, spill loads/stores, local memory, warp execution efficiency, eligible/issued warps, stall reasons, FP64/INT instruction counts, cache hit rates, DRAM traffic, achieved clocks, occupancy, kernel duration, initialization/cache hit/miss and cancellation latency. Distinguish execution-pipe saturation from dependencies and memory stalls. Power sampling must capture board energy during well-defined wall intervals; use integrated `∫P(t)dt`, not a single screenshot. WDDM per-process VRAM may be unavailable; report device-wide memory separately.

## 9. BLAKE3 optimization

**[VS, MD]** BLAKE3 uses 64-byte blocks, a chaining value, flags and a chunk counter. The inspected CUDA stage has `blake3Hash80` and `blake3Hash32`: 80-byte first pass currently compresses a 64-byte CHUNK_START block then a 16-byte CHUNK_END|ROOT block; the 32-byte last pass uses CHUNK_START|CHUNK_END|ROOT. Because the nonce occupies bytes 76–79, the first block is invariant per header template. Compute its chaining value once (not a finalized BLAKE3 digest of 64 bytes: that would have the wrong ROOT/CHUNK_END flags). The second block contains fixed bytes 64–75 and the candidate nonce as a little-endian word, with correct length, padding and flags. This reduces per-nonce compression calls from three to two after job-local matrix-seed caching. The masked seed can reuse the same first-block CV with nonce zero. Test against the existing BLAKE3 CPU oracle and complete digests before integrating. HTN may have a different preimage layout and cannot be assumed to share this midstate optimization exactly.

Further options: specialize compile-time message permutation/round constants; keep state words in registers; use funnel-shift/rotate codegen where available; avoid variable array indexing that spills; constant-fold padded second-block words; specialize 32-byte final compression; fuse target check or compare high target words first when correct. The BLAKE3 round function is add/rotate/XOR; preserve modulo-2^32 arithmetic. Avoid attempting to reuse state after nonce-dependent operations without formal dataflow analysis. Check output order independently. Amdahl's law: if baseline time fraction b is spent in BLAKE3/other unchanged work, maximum end-to-end speedup after arbitrarily accelerating the matrix is 1/b. For illustration b=0.05 caps speedup at 20×, b=0.02 caps at 50×. Measure b before concluding that BLAKE3 is or will become dominant. After integer optimization, re-profile to see whether the two remaining compressions, state transition loop or nonlinear replay dominate.

## 10. Correctness, candidate recall and effective hashrate

### 10.1 Definitions and formulas

Let strict digest be D, approximation A, integer target T (canonical byte order). Define `V=(D<=T)`, `W=(A<=T)`; use actual target comparison contract in miner. Digest agreement `a=P(A=D)`, sensitivity/recall `r=P(W|V)`, false positive probability `q=P(W|not V)`, strict candidate prevalence `p=P(V)` (for a uniform 256-bit hash and inclusive target, `(T+1)/2^256`). Precision `P(V|W)=pr/[pr+(1−p)q]` when denominator nonzero. Record counts TP, FP, FN, TN separately. A near-equal floating intermediate, branch agreement, equal packed bytes, equal full digest, and valid target are different metrics. One differing packed byte generally randomizes final BLAKE3 output. Strict verification removes FP submissions but cannot recover FN if approximate search never returns those nonces.

A rough avalanche model assumes that when digest differs, approximate and strict target outcomes are independent, and agreement is independent of target membership. Then `r≈a+(1−a)p`; `P(W)≈p`; `P(FP)≈(1−a)p(1−p)`. At low p, `r≈a`. These assumptions are unproven and must be tested across headers and targets. Full agreement can be an informative proxy but cannot be substituted for candidate recall. For tiny p, actual valid candidates are rare; use controlled easier targets for sensitivity estimates and separate real pool tests.

Let G be raw GPU nonce rate excluding setup, B average batch size, τ unhidden fixed time per batch, J nonces per job, I job preparation seconds, f fraction of nonces requiring strict replay, c_F seconds per replay on the same serialized resource, c_V seconds per candidate verification on a serialized resource. A simple conservative model is

`H_wall = 1 / (1/G + τ/B + I/J + f*c_F + [p*r+(1−p)*q]*c_V)`.

`H_eff = H_wall * r * (1−s) * (1−u)`, where s is valid-candidate stale loss and u other valid-work submission loss, both conditional in the measured population. Effective hash-equivalent rate is not raw GPU throughput. For asynchronous verification, measure producer/consumer bottleneck and overlap rather than summing overlapping timers. If verifier capacity is Vcap candidates/s, sustainable GPU production requires `H_wall*P(W)<Vcap`, with bounded queue and backpressure. Report candidate verification throughput and end-to-end wall time separately.

Hypothetical example: strict engine 2 MH/s; approximate engine 20 MH/s raw, 99% recall, combined wall efficiency 90%, 1% stale loss and no other loss gives 17.64 MH/s effective. A 60 MH/s engine with 90% recall and 95% wall efficiency gives 51.3 MH/s before stale loss. These are arithmetic examples, not observations. A slower 40 MH/s engine with 99.99% recall may be more reliable but not automatically higher effective rate. Choose based on accepted work, power, latency, and policy.

### 10.2 Network safety and accounting

Every returned candidate is recomputed by the unchanged pinned Core/OpenLibm oracle using immutable header+nonce, and its canonical digest checked against the assigned target and job eligibility immediately before submission. Existing helper-side and parent-side verification must remain unless separately reviewed. Existing strict mismatch quarantine cannot simply be disabled to accommodate approximations: explicitly distinguish expected approximate *prefilter false positive* (never submitted, counted and bounded) from unexpected strict engine mismatch, protocol corruption or candidate identity inconsistency (fail closed/quarantine). Treat stale, duplicate, low-difficulty and invalid-digest rejects separately. Maintain both block target and share target checks as required by existing protocol. Preserve reconnect generation, nonce scheduling, cancellation and duplicate prevention.

For accepted-work telemetry, use `Σ expected_hash_work(T_i)/wall_seconds` over accepted shares, with `expected_hash_work≈2^256/(T_i+1)` under the uniform-hash model. If using pool difficulty, use the pool's actual diff1 target and scale, not generic Bitcoin assumptions. This estimate is noisy (Poisson/compound Poisson); disclose exposure and confidence intervals, and distinguish worker-reported instantaneous kernel rate from pool-derived rate. Do not tune difficulty or change pool policy in this miner research task. No real-pool submissions are authorized by this report.

## 11. CPU research harness design

### 11.1 Structure and proposed interfaces

Implement an isolated, opt-in CPU tool before changing the CUDA engine. Names below are proposed, not confirmed existing files:

- `tools/research/hoohash_precision_probe.cpp`: CLI reading validated 80-byte fixtures; modes baseline, shadow quantization, mixed, modular, certified hybrid.
- `tools/research/hoohash_trace.hpp`: fixed trace schema and trace sinks; binary or compressed JSONL for a bounded subset, aggregate counters for large runs.
- `tools/research/fixed_point.hpp`: unsigned and signed encodings, explicit RNE/truncation, checked arithmetic, interval error primitives; use portable C++ or compiler-specific multiword helper behind tested abstraction.
- `tools/research/generate_precision_corpus.py`: deterministic independent header templates, nonce ranges, seed manifest, boundary case catalog.
- `tools/research/analyze_precision.py`: summary, first-divergence distribution, target ROC-like recall/FP analysis, confidence intervals, holdout results.
- `tests/research/`: arithmetic boundaries, modular identities, cross-row state, low-byte packing, oracle parity, invalid inputs, deterministic serialization, negative/overflow behavior.

Keep existing `pepepow-kat` and pinned Core/OpenLibm as separate independent oracle. A trace-instrumented mirror must itself match the unmodified oracle across full digest corpus; do not use the same candidate function to generate expected outputs. Trace instrumentation can affect optimization and performance, so use a separate build from timing builds. Test exact rounding mode and source order; prevent global compiler flags from accidentally changing the strict path. CMake opt-in options should fail if dependency pins dirty/missing, rather than falling back to system libm.

Proposed interface:

```cpp
struct PrecisionConfig {
  Engine engine;  // Strict, ExactOpt, MixedQ64, ModularQ32, Hybrid
  unsigned coefficient_frac, term_frac, accumulator_frac;
  Rounding rounding;
  NonlinearPolicy nonlinear;
  GuardPolicy guard;
};
struct Summary {
  uint64_t nonces, digest_equal, mixed_bytes_equal, branch_disagreements;
  uint64_t complex_cells, zero_complex_cells, medium, intermediate, high;
  uint64_t overflow, nonfinite, fallbacks, tp, fp, fn, tn;
  // histograms: branch distance, row-boundary distance, term error, first divergence
};
for (const HeaderTemplate& h : corpus) {
  auto prepared = candidate.prepare(h.masked(), config);
  for (uint32_t nonce : h.nonces) {
    auto reference = pinned_core_digest(h.with_nonce(nonce));
    auto observed = candidate.digest(prepared, nonce, config);
    compare_full_digest_and_all_targets(reference, observed, summary);
    // On mismatch, save the first divergence and exact reproduction fixture.
  }
}
```

For performance, compute strict expected digests once per immutable corpus and store SHA-256 of fixtures and transcript with pins. For detailed comparison, use instrumented reference on sampled/mismatching cases; ensure trace builds agree. At 10M nonces, 32-byte reference digests alone require ~320 MB plus metadata. Full 4096-cell traces are enormous (~40.96 billion cell records); stream aggregates, limit trace sample, and persist only representative/mismatch cases. Do not log wallet credentials, private keys, or unrelated pool payloads.

### 11.2 Corpus design and numerical stress

| Stage | Nonces | Purpose | Split and acceptance |
|---|---:|---|---|
| Smoke | 10k | detect gross incompatibilities and branch bugs | retain existing four-template fixtures and fixed KATs; each template covers all low bytes |
| Screening | 100k | compare Q widths/round modes and approximations | several independent historical/random templates; optimize using development split only |
| Selection | 1M | estimate agreement, recall and fallback costs | freeze candidate configs; separate header-level holdout and adversarial set |
| High-confidence | 10M+ | narrow mismatch intervals and reveal rare paths | held-out independent templates and seeds; evaluate multiple targets, preserve reproducibility |

Include historical PEPEPOW headers with verified provenance and endianness; randomized 76-byte templates with reproducible seeds; nonce 0, `UINT32_MAX`, adjacent values and all 256 low bytes; v=0 patterns, `X=0` synthetic stage fixtures (not necessarily feasible header digests), maximum X, matrix endpoints, row-pair carry, cross-row zero behavior, residue thresholds near 0/20.48/1024, all nonlinear family and argument boundaries, explicit special-case π/2 and 3π/2 thresholds, large x with floating argument-reduction boundaries, conversion and rounding ties, exceptional/invalid-length input. Separate directly constructed stage fixtures from naturally attainable header examples; use them to test helpers, not estimate real distribution. Stratify by header/job because nibbles repeat over all rows and branch events are correlated. Derive stress cases using a search for small reference branch/truncation margins; preserve held-out ordinary random samples to avoid biased agreement estimates.

### 11.3 Statistical confidence

With n independent Bernoulli digest comparisons and zero mismatches, the one-sided exact 95% lower confidence bound on success probability is `0.05^(1/n)`. To support success at least p0, use `n >= ceil(log(0.05)/log(p0))`:

| Desired lower bound | Minimum independent comparisons, zero failures |
|---|---:|
| 99% | 299 |
| 99.9% | 2,995 |
| 99.99% | 29,956 |
| 99.999% | 299,572 |

At 10,000 zero mismatches, one-sided 95% lower bound is ~99.9700%; 10M zero mismatches implies upper mismatch bound about 3.0e−7 under independence. Nonzero failures require exact Clopper–Pearson or Wilson intervals; for multiple configs selecting the best, use independent holdout (and adjust for multiplicity when claiming simultaneous bounds). Header clustering invalidates naive independent assumptions; use multiple templates, per-header estimates and cluster/bootstrap uncertainty where suitable. A million nonce comparisons are not a million valid candidates for recall: for an easier target with p=1/1024 expect ~977 positives, so a zero-miss recall lower bound is only ~99.69%. Choose target ladder, e.g. p≈1/16,1/256,1/4096, and realistic target tests; report actual positive counts and conditional intervals. Statistical evidence does not prove universal exactness. For certified mode, require both proof obligations and zero unexplained differences.

## 12. Benchmark plan and acceptance gates

### 12.1 Experiment matrix

Use RTX 3060 sm_86 first, native Windows 11 and WSL/Ubuntu as available. Record exact build/commit, compiler, driver/toolkit, device, SMs, clocks, thermal state, power cap, VRAM, OS, engine configuration, corpus SHA, batch/job lifetime and warmup. Use same source inputs, nonce coverage, target definitions, cancellation deadlines, and measurement intervals. Existing local machine paths and hardware are owner-controlled; no physical run occurred in this report. First benchmark offline and loopback, not a real pool.

| Variant | Purpose |
|---|---|
| S0 unchanged strict FP64 | reference baseline |
| S1 strict + cached BLAKE3 CV, matrix A, zero-skip and exact predicate | isolate exact work removal; enable independently |
| Q64 f=12/16/20/24/26/28/30/32 | precision/throughput frontier |
| Q32 modular f≤22, split Q28 | INT32-oriented representation frontier |
| FP32 bounded terms + strict nonlinear inputs | conversion and sensitivity comparison |
| Hybrid guard and certified fallback | actual fallback frequency, parity/recall, wall cost |
| Selective nonlinear approximations | individual medium/intermediate/high speed/accuracy contribution |
| Kernel tuning and fusion | after arithmetic candidate selected; vary blocks, unroll, buffers, cache placement |

Report at least 5 repeated warmed steady-state intervals per config with median, range/IQR, and total wall including initialization and job changes. Compare 1, 5, 20-second artificial job lifetimes and realistic measured pool behavior, with explicit target/candidate density and stale accounting. Use long enough interval to stabilize clocks; for each run capture raw hashes/s, effective hash-equivalent/s, digest agreement, recall, fallback fraction, FP/FN counts, verifier cost/queue depth, power/J, hashes/J, VRAM, ptxas registers/spills, occupancy, GPU kernel timing, cache hits and initialization, stop/cancel latency. Report all measurement definitions; do not equate hash/W from active-only timing to wall efficiency. Existing long soak may be postponed while arithmetic changes, but release reliability gates remain independent.

### 12.2 RTX 3060 experimental tiers

| Tier | Investigation focus | Go/no-go |
|---|---|---|
| 5 MH/s | remove exact repeated work, quantify branch fraction, cheap simple loop | compare to reproducible current S0; no claim if baseline scope differs |
| 10 MH/s | Q64 or Q32 modular hot loop, compact coefficients, profiler | full-digest and candidate recall thresholds plus wall improvement |
| 20 MH/s | optimize complex path and divergence, avoid costly conversions | inspect FP64/INT budget and real bottleneck |
| 40 MH/s | advanced exact/approx hybrid, nonlinear range reduction, fusion | validate recall, power, fallback load, latency; stop if effective gain disappears |
| 60 MH/s | near peak efficiency, very cheap common path, rare expensive fallback | hardware-dependent milestone only; theoretical budget stringent; no guarantee |

### 12.3 Proposed gates (owner review required)

These thresholds are proposed Research 08 experiment gates, **not changes to formal G0–G5 or distribution approval**.

- **G-R08-A: source** — record exact pins/clean worktree, oracle flags, checked licenses, direct references, current PR status; reproduce current KAT and existing full digest suite before code changes.
- **G-R08-B: instrumentation** — traced strict path agrees with independent oracle in all 10k + fixed cases, deterministic counts, valid stage ranges, no missing rows/cells, explicit overflow/nonfinite handling.
- **G-R08-C: optimized exact** — zero differences in fixed vectors, 100k screening, then ≥1M independent ordinary and stress fixtures; proof/review for each claimed exact identity; no regression in protocol/lifecycle tests. Zero observed mismatches alone does not establish proof.
- **G-R08-D: experimental approximate** — initially report all configs, no production threshold assumed. Suggested candidate selection target: ≥99.9% full digest agreement and candidate recall lower confidence bound ≥99.9% on prespecified easier targets; report per-header tail behavior, no submitted invalid digest, measurable effective speed advantage. If an alternative misses the threshold but has unusually large effective speed, retain as research only and seek explicit policy decision before release. Owner may tighten thresholds; do not silently relax them.
- **G-R08-E: certified hybrid** — formal enclosure/branch/truncation audit; adversarial tests; zero unexplained digest differences in ≥10M holdout + KAT/stress; exact fallback before final digest if any uncertainty; record fallback causes and costs.
- **G-R08-F: hardware** — physical sm_86 runs, same fixed corpus, compiler flags and complete digest evidence, actual accepted-candidate simulations, thermal/power and cancellation checks; run Windows/WSL native paths as supported, not mock-only evidence.
- **G-R08-G: integration** — immutable job identity, matrix cache invalidation, nonce coverage, no duplicate/stale submissions, bounded candidate queue, existing IPC and GUI tests, both canonical candidate verifiers, fail-closed on bad digest or unsupported engine. Experimental mode opt-in and clearly labeled.
- **G-R08-H: release** — owner approval for approximate policy and engine defaults, independent license/distribution clearance, package smoke, reliability/soak gates, reproducible build and benchmark documentation. No public binary or production label solely from Research 08.

Performance go/no-go: require repeatable positive improvement in *effective* rate under matched workload. Suggested initial practical filter: ≥10% wall-rate improvement at equal accuracy/recall, or demonstrable hashes/J/latency improvement. Larger changes should justify complexity and memory cost. This is a proposed engineering threshold, not observed speedup.

## 13. Cross-platform portability

Keep algorithm math, corpus schema, integer rounding and guard logic backend-independent, with explicitly tested CPU and CUDA implementations. A portable unsigned modular Q format can map well to x86-64 AVX2/AVX-512 and ARM NEON, but sequential state across each nonce means SIMD should generally process independent nonces lane-wise. Avoid assuming an AVX2 vector 64-bit multiply maps to a single instruction. Packed 32-bit arithmetic and mask/blend can help; masked operations on AVX-512 may reduce branch overhead, but gather/scatter and trig range reduction cost matter. Keep strict scalar oracle independent and avoid compiler fast-math flags in that path. Embedded processors (e.g. ESP32-S3) may benefit from precomputed small coefficients, 32-bit modular arithmetic and lower precision experiments, but memory capacity, absence of fast FP64 and power/accuracy tradeoffs require separate validation; do not inherit RTX thresholds blindly.

AMD HIP/ROCm: translate well-tested representation and pure functions after NVIDIA evidence, not before. Evaluate actual RDNA/CDNA FP64/INT throughput, wavefront width and lane-divergence behavior (wave32/wave64 differs), register/shared-memory pressure, compiler lowering and driver/platform support. Use official device-specific docs and actual hardware. Keep OpenCL as an option if the target cards/platform support warrants it; do not build multiple backends speculatively. A portable CPU harness and engine interface are the immediate reuse investment.

## 14. Software architecture and safety integration

The current persistent CUDA subprocess retains context, bounded buffers/events, matrix cache and IPC, with existing one-shot default. The GUI is a launcher/consumer of structured events, not an arithmetic implementation. Preserve the established host, Stratum, GUI, cancellation, scheduling, build and oracle.

| Engine | Role | Default / behavior |
|---|---|---|
| `strict-fp64-v110-v1` | unchanged reference search | keep existing behavior/default until approved |
| `exact-opt-v110-v1` | source-order-preserving optimized implementation | selectable after exact gates; strict fallback on capability failure |
| `mixed-experimental-v110-qXX-v1` | research approximate engine | explicit opt-in, no hidden default, label approximate, canonical verification mandatory |
| `hybrid-certified-v110-v1` | approximation plus certified strict replay | promote only after proof, large corpus and hardware gates |
| `validated-fast-v110-vN` | validated shipping engine with documented policy | owner approval; exact/approx status must remain visible |

Proposed names are illustrative; align with existing CLI/IPC schema, not a breaking redesign. Separate arithmetic-engine selection from one-shot/persistent process selection. Include engine ID, version, precision parameters, rounding, compiler flags and architecture in cache identity/telemetry. Query device capabilities; if an optional engine unsupported, report explicit fallback to strict or fail according to requested policy. Never silently downgrade exact mode to approximate. Use test-only research flags and offline mode initially. Preserve bounded result queue, generation/session IDs, job header and nonce identity, target checks and sanitized event output. Instrument raw search attempts, exact fallback nonces, verified candidate count, invalid prefilter positives, digest mismatches, accepted/rejected/stale counts, job-cache hits and throughput definitions. Distinguish diagnostic digest agreement sampling from mandatory candidate verification. Existing protocol should not trust candidate digest/nonce from untrusted child without parent checks.

## 15. Implementation roadmap (R08-A through R08-I)

All paths named as new are proposals; confirm actual directory conventions before implementation. Keep changes small, reviewable and independently reversible. Preserve strict engine and gate authority. Expected effects are qualitative hypotheses, not measured values.

| Phase | Objective and work | Dependencies/files | Tests / acceptance | Impact, risk and go/no-go |
|---|---|---|---|---|
| R08-A | Re-pin main, PR status, Core/OpenLibm; inspect missing upstream/public sources, prior research 01–07, CPU adapter and current GPU source; baseline profile and license manifest | `docs/research/`, `docs/G0_SOURCE_AUDIT.md`, `docs/sources/`, `tools/gpu/`; new `docs/research/r08-source-manifest.json` | existing KAT/CTest, exact build flags, recorded baseline; note inaccessible sources | no direct speed gain; necessary audit, do not proceed on oracle uncertainty |
| R08-B | CPU trace, branch counters, sensitivity and differential framework | R08-A; proposed `tools/research/hoohash_precision_probe.cpp`, trace and corpus tooling | 10k+fixed parity, deterministic traces and all threshold fixtures | high information gain; abandon trace mirror if not independently equivalent |
| R08-C | Exact cache CV and A/T; zero skip; state/low-byte simplification | R08-B, GPU digest stage and tests; separate feature flags | exact proofs/review, full 100k then 1M comparisons; cross-row zero case | remove repeated work; reject if any unexplained parity failure |
| R08-D | Q f sweep, Q64/32 modular, split scales and rounding | R08-B/C; `fixed_point.hpp`, CPU harness | 100k development, 1M frozen holdout, recall CI, overflow/guard counts | potentially large; reject configs with poor recall or no effective improvement |
| R08-E | Mixed kernel with strict complex input; compare LUTs/INT32/64 | R08-D; proposed `tools/gpu/cuda_hoohash_mixed_stage.cuh` and experiment target | actual sm_86 full digest and stage traces, no default change; profile SASS | primary speed path; stop if conversions/spills negate gain |
| R08-F | Candidate recall, guard/fallback and effective rate evaluation | R08-E, canonical verifier and synthetic target corpus | 1M/10M holdout, target ladder, no invalid submissions in loopback, proof obligations for certified claim | protects mining effectiveness; distinguish approximate vs exact |
| R08-G | Selective nonlinear optimization, compaction, cache/occupancy/fusion | R08-E/F; separate kernel variants | each change measured/compared, no regression; 5/10/20/40/60 tiers only if evidence supports | high upside, high precision risk; drop methods that reduce effective speed |
| R08-H | Integrate chosen engine into persistent process and existing CLI/GUI | R08-F/G; existing resource/cache/IPC contracts; event schema | existing native/IPC/GUI suite, cache/job fencing, cancellation, candidate queue and verification | preserve product investment; no release default without owner approval |
| R08-I | Architecture-specific tuning and future HIP/CPU SIMD | R08-H or stable math interface; separate backend proposal | exact corpus/recall on actual device/toolchain; license/package review | later portability, avoid delaying sm_86 work |

### 15.1 Codex implementation-ready tasks (start here)

**First PR: R08-A/B, CPU-only, no arithmetic production change.**

1. Sync current main read-only, record starting SHA and open PR exact heads; do not merge unrelated lifecycle work. Read `AGENTS.md`, roadmap, acceptance matrix, research ledger, source manifests, CUDA source and current CPU oracle adapter. Confirm pinned Core `bc08108...`, OpenLibm `9fbeafc...`, compiler flags and independent KAT.
2. Add R08 report to `docs/research/` and research index in a documentation commit if owner approves. Keep previous reports/evidence; do not overwrite gate status or claim package clearance.
3. Add opt-in offline CPU trace harness and deterministic corpus generator. Reuse existing oracle executable or link the separately pinned clean source through established build options. Ensure no test obtains expected digest from the candidate implementation. Add known vectors, nonce-low-byte coverage per template, cross-row branch behavior and rounding-boundary cases.
4. Produce a machine-readable summary for 10k strict comparisons: exact full digest parity, total cells, simple/complex counts, zero-nibble counts by branch, family/adjustment counts, magnitude/threshold margins, first-difference traces if any. If pinned reference cannot run, report blocked; no substitute system libm or made-up results.
5. Add Q64 shadow conversion and Q32 modular candidate in separate test-only code, quantizing simple term boundary only; keep x/z and complex transforms strictly reference. Verify terms, state transitions, packed bytes and digest; sweep f in {12,16,20,24,26,28,30,32} and RNE/truncation, plus Q22 modular. Record errors and confidence intervals. Use CPU results to choose candidate configs, not GPU speed claims.
6. Run available native and CI tests, provide exact commands, exit codes, source and corpus SHAs. Open a draft PR with explicit next step and limitations; no live pool, public release, dependency redistribution or automatic merge. Require actual hardware later for speed.

**Second PR: exact CUDA optimizations.** Independently add BLAKE3 CV reuse, strict A precompute and zero-nibble skip, each toggleable; prove source-order equivalence and run full digest checks including cross-row transitions. Record kernel and end-to-end profiles. Reject any unexplained mismatch rather than loosening the test.

**Third PR: mixed CUDA prototype.** Introduce new engine target/source with unchanged existing strict binary, implement highest-ranked CPU configs, compare coefficient and term tables, modular/split vs 64-bit accumulation. Run hardware tests on RTX 3060, inspect PTX/SASS and record raw/effective rates, recall/fallback. If physical device is unavailable, build/CPU tests can progress but mark hardware evidence pending. Only then investigate approximate nonlinear math or compaction.

### 15.2 Minimum result record for every experiment

```
source_main_sha, experiment_head_sha, core_sha, openlibm_sha
engine, rounding, per_stage_frac_bits, guard_policy, compiler_flags
os, compiler, gpu, driver, toolkit, sm_count, clock, power_cap
corpus_sha256, seed, header_count, nonce_count, target_ladder
full_digest_equal, first_divergence_histogram, branch/family_counts
TP,FP,FN,TN per target, exact_fallback_count, overflow/nonfinite_count
raw_kernel_Hs, active_Hs, wall_Hs, effective_Hs, hashes_per_joule
init_ms, batch_ms, cache_hit_rate, verifier_ms, cancellation_ms
registers, spills, occupancy, actual_commands, exit_codes, limitations
```

## 16. Source provenance and licensing

**[VS]** The pinned Core HooHash source carries an MIT notice and identifies upstream Hoosat commit `9634f114...`; that revision's LICENSE is MIT. The repository source audit records historical GPL-3.0-or-later file headers at the same upstream revision and the author's explicit GPLv3-to-MIT change; retain this provenance rather than treating every copy of HooHash as MIT automatically. The root `LICENSE` file lookup in the miner returned 404, so do not assume the miner repository itself has a selected overall license from its public availability. Inspect `AGENTS.md`, current source manifest and notices. Confirm rights to each new contribution. The OpenLibm license document lists MIT, BSD, ISC, FDLIBM notice-preservation and LGPL for certain tests; review exact linked translation units and runtime closure. BLAKE3 upstream offers CC0/Apache-2.0 according to the project source audit; verify actual vendored differences and file notices. CUDA Toolkit/runtime, Qt and Windows runtime dependencies have their own distribution terms. This report does not approve redistribution, resolve all legal questions, or supersede prior G3 package review.

For external miners, reading a public algorithm and independently deriving mathematical transformations does not grant permission to copy arbitrary source or proprietary implementation. ccminer source/license could not be obtained directly here; no reuse recommendation beyond independent ideas. Keep a file-level provenance ledger with author, source URL, commit, file, blob SHA, SPDX expression or uncertainty, changes, and notices. If incompatible or ambiguous, do not copy. Seek owner/license review where needed. Do not reverse-engineer Foztor or other proprietary binaries. A public benchmark is not an implementation disclosure or license.

## 17. References (direct sources)

Primary repository snapshots and source URLs are listed in §2. Additional references:

1. PEPEPOW Miner [research index](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/docs/research/README.md), [research ledger](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/docs/RESEARCH_LEDGER.md), [G0 implementation notes](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/docs/G0_IMPLEMENTATION_NOTES.md), and [development status](https://github.com/edisontw/pepepow-miner/blob/af8c6a1d4e38412c7030262b3ef24ea65b38a146/docs/DEVELOPMENT_STATUS.md). Index and ledger examined directly; implementation notes linked by audit, not fully re-read.
2. [OpenLibm license at pinned revision](https://github.com/JuliaMath/openlibm/blob/9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94/LICENSE.md); [current license document](https://github.com/JuliaMath/openlibm/blob/master/LICENSE.md) examined directly.
3. BLAKE3 Team, [BLAKE3 specification source](https://github.com/BLAKE3-team/BLAKE3-specs/blob/master/blake3.tex), and [BLAKE3 IETF draft](https://github.com/BLAKE3-team/BLAKE3-IETF/blob/main/rfc-b3/draft-aumasson-blake3-00.txt). Specification search excerpts and CUDA source support block/flag analysis.
4. NVIDIA, [CUDA C++ Best Practices Guide — instruction throughput and numerical accuracy](https://docs.nvidia.com/cuda/cuda-c-best-practices-guide/), [Compute Capabilities](https://docs.nvidia.com/cuda/cuda-programming-guide/05-appendices/compute-capabilities.html), and [CUDA 12.9.1 Programming Guide](https://docs.nvidia.com/cuda/archive/12.9.1/cuda-c-programming-guide/index.html). Accessed through web search/retrieval on 2026-12-10; guide versions displayed by retrieved snapshots differ, use local toolkit-matched docs when implementing.
5. NVIDIA, [GeForce RTX 3060 Family product specifications](https://www.nvidia.com/en-us/geforce/graphics-cards/30-series/rtx-3060-3060ti/).
6. NVIDIA, [PTX ISA](https://docs.nvidia.com/cuda/parallel-thread-execution/index.html) and [Nsight Compute Profiling Guide](https://docs.nvidia.com/nsight-compute/ProfilingGuide/).
7. [Foztor public downloads](https://htn.foztor.net/) (retrieved stale snapshot; December statements in brief are not independently verified); [benchmark directory](https://htn-dl.foztor.net/benchmark/) (inaccessible).
8. [ccminer-tpfuemp](https://github.com/tpfuemp/ccminer-tpfuemp) (indexed README supports algorithm availability, direct HooHash directory/license retrieval unsuccessful); [fkfc-miner-releases](https://github.com/hempy420/fkfc-miner-releases/releases/) (inaccessible).
9. [PePePow_multi-hashing](https://github.com/MattF42/PePePow_multi-hashing) (follow-up audit target; not directly inspected).
10. For follow-up approximation tooling: [MPFR](https://www.mpfr.org/), [Sollya](https://www.sollya.org/), [ROCm documentation](https://rocm.docs.amd.com/). These are proposed references, not directly audited in this report.

## 18. Explicit answers to the ten research questions

1. **Why less FP64?** The 4096-cell loop has a simple branch consisting of a job-invariant scaled matrix coefficient, a nibble multiply, addition and a threshold derived from a small residue. Much of this can potentially be represented by integer operations, with full precision reserved for large-argument nonlinear input. Actual complex frequency and instruction cost remain unmeasured. **[VS/MD/HV]**
2. **Why Q28?** Its fractional quantum is small enough to limit cumulative term quantization on bounded row values, and a 64-bit representation covers the row envelope. It avoids many FP64 operations if conversion and precomputation are handled well. It cannot cover the full nonlinear input. **[MD/EH]**
3. **Can Q28 be replaced?** Yes as an experimental representation: Q24/Q26/Q20 or unsigned 32-bit modular Q22, mixed scales and split integer/fractional state are plausible. No specific width can be declared optimal or exact until differential and device results exist. **[MD/EH/HV]**
4. **What can be eliminated?** Per-nonce first-block BLAKE3 compression through valid CV reuse, repeated simple coefficient multiply, redundant factor expressions, expensive zero-nibble transform when finite behavior is established, and unused final state. Full term LUTs are conditional on cache economics. **[MD/HV]**
5. **Which are exact?** Exact integer header/nonce/byte operations, valid CV reuse, caching the identical reference-rounded term, and carefully proved factor/low-byte simplifications are candidates for exactness. Preserve state order and original rounding; zero-skip needs finite-path proof. Never equate mathematically equivalent real arithmetic with the binary64 consensus. **[VS/MD]**
6. **Best speed/accuracy approximations?** First quantize simple terms/accumulator and retain nonlinear input; then explore 32-bit modular residue, high-family rsqrt, bounded functions after accurate range reduction, and guarded variants. Avoid FP32 conversion of large trig input. Rank by measured effective rate and recall, not numerical MSE. **[EH/HV]**
7. **Can selective fallback work?** Potentially. Correctly enclosing branch and truncation states and replaying uncertainty before final hashing can retain exactness with lower average cost. A heuristic guard plus exact candidate verification is safe for submitted shares but not provably recall-complete. Measure uncertainty rate and cost. **[MD/EH/HV]**
8. **Most promising RTX 3060 approaches?** Precompute A/T, exploit INT32 modular Q22 or split Q28, remove zero work, reduce FP64 factor updates, keep strict large-angle reduction initially, then profile compaction/fusion. The idealized 60 MH/s budget allows only ~13 INT32 and ~0.41 FP64 results per cell on the assumed 28-SM device, making actual instruction and divergence measurements critical. **[MD/HV]**
9. **First implementation?** R08-A/B offline source and CPU precision harness; then exact BLAKE3/cache optimizations and mixed CPU sweep, followed by a separately selectable sm_86 CUDA prototype. Do not rewrite the persistent engine or GUI. **[EH]**
10. **Before release?** Independent pin/oracle checks, adversarial and ≥10M holdout for high-confidence hybrid validation, target-specific recall/FP/FN confidence, actual RTX 3060 and supported-platform benchmarks, canonical candidate and lifecycle/Stratum tests, accuracy-policy and license review, package/distribution and stability acceptance. No premature production claim. **[EH/HV]**

## 19. Final decision and outstanding limitations

Proceed with a source-grounded R08-A/B development branch. Preserve the current strict path and completed stability work as a checkpoint. A CPU study can run before new physical CUDA experiments. The primary opportunity is integer treatment of the frequent simple/state loop while retaining trustworthy handling of the rare or sensitive nonlinear work; the actual frequency is still an open question. A high-performance solver should be evaluated by valid candidate recovery, end-to-end accepted work and energy, not merely raw nonce counting.

Outstanding: exact current open PR number/head and commit timestamps; full reread of research 01–07 and CPU adapter; direct inspection of PePePow_multi-hashing and public competitor HooHash kernels/licenses; independent confirmation of December release/benchmark claims; measured branch frequencies, precision sweep, CUDA instruction counts, throughput, power, VRAM, fallback rate and real candidate recall; rigorous exactness proof for modular/guarded paths; hardware and distribution acceptance. The report does not invent these results. The requested research scope is addressed as a new implementation-oriented working report, with these limitations retained for the next Codex phase.
