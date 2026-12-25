# GPU throughput stage 5 Q28 assessment

## Decision

The CPU research probe passed the frozen and holdout full-digest checks with
whole-nonce fallback. The conditional bound below applies to identical strict
binary64 terms under the stated arithmetic assumptions. GPU Q28 integration,
fallback cost, paired performance and session performance remain unmeasured.
Stage 5 is therefore pending its performance criteria. Keep the exact FP64
path as the selectable candidate and the strict implementation as the default.

## Method and results

The standalone probe includes the unmodified pinned Core implementation for
matrix generation and nonlinear terms. It evaluates the strict digest for
every nonce, then checks the certified result or uses the strict digest when
the certificate declines the nonce. A certified mismatch exits nonzero and
prints the header, nonce and both full digests. This is a correctness probe and
does not measure accelerated execution.

| CPU input set | Nonces | Certified | Branch fallback | Row fallback | Range fallback | Digest mismatches |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Frozen | 1,000,000 | 999,968 | 4 | 28 | 0 | 0 |
| Generated holdout | 2,176 | | | | | |
| Historical Q22 failure neighbors | 15 | | | | | |
| Combined holdout | 2,191 | 2,187 | 0 | 4 | 0 | 0 |

The holdout combines 32 separately generated SHAKE-256 header templates with
nonce ranges at zero, the signed 32-bit boundary and the uint32 upper boundary.
The five historical failure templates and their adjacent nonces are a
separate, deliberately selected set from the frozen corpus. The independently
built Core oracle was also sampled in 17 frozen segments and 37 holdout
segments. All samples matched.

The frozen schedule SHA-256 is
`6845c2952ffb5f666814ecc2f8bf380a2785b2a4be418a60bdf4c5c8399ce821`.
The full digest stream SHA-256 is
`9f4c8b7660b5cb055097fac83aa63fe64caf7111b0d92af745602084314a08b8`,
matching the stage 2 pinned stream. The 4-, 8- and 12-bit target counts were
62,907, 3,957 and 250. Full-digest equality establishes zero missed or added
target candidates for these cases. The holdout target counts were 154, 9 and 1.

See the [frozen summary](gpu-throughput-stage5-frozen-20261223.json),
[holdout summary](gpu-throughput-stage5-holdout-20261223.json),
[run manifest](gpu-throughput-stage5-manifest-20261223.json) and
[input rejection checks](gpu-throughput-stage5-input-validation-20261223.json).
The manifest was verified before and after each run. The raw digest streams,
segment records and sampled oracle files remain under
`build/gpu-throughput-20261223/q28-frozen` and
`build/gpu-throughput-20261223/q28-holdout`.

## Conditional bound

The claim requires the same matrix, hash, branch order and binary64 term
operations as the pinned Core. Each accepted term must be finite, nonnegative
and below 80,000. A zero nibble must contribute zero. The host must evaluate
binary64 operations with round-to-nearest, ties-to-even, without contraction or
excess precision. The probe rejects a different rounding mode at startup.
The tested x86-64 compiler reports radix 2, a 53-bit double significand,
`FLT_EVAL_METHOD` equivalent to 0 and SSE2 math.

Let `S = 2^28` and `M = 1024 S = 2^38`. For each accepted binary64 term `t`,
the probe adds `roundEven(t S)` to an integer sum modulo `M`. Scaling by
`S` is exact in this range. Quantization contributes at most half a tick.
The strict row has at most 64 additions and remains below
`64 × 80,000 + 64 × 2^-31 < 2^23`. Each binary64 addition therefore rounds by
at most `2^-31`, or one eighth of a Q28 tick. The combined error per nonzero
nibble is at most five eighths of a tick. One tick per nonzero nibble is a
conservative radius. Adding a positive zero is exact.

The radius bounds the unwrapped strict row sum against the quantized sum.
Before each branch, the probe rejects an interval that could cross the
modulo boundary. It chooses the complex branch only when the entire interval
is at or below the binary64 `0.02` threshold and the simple branch only when
the entire interval is above it. The integer comparison uses the floor of
`0.02 × M`. The previous row's selector and radius carry into the first
branch of the next row, as in Core. At row end, the probe rejects an interval
that could cross an integer boundary. Otherwise the low byte of the integer
part agrees with Core. The additions fit in unsigned 64-bit arithmetic under
the term limit.

Starting with the zero selector, these checks preserve each branch and each
row byte by induction. The same final BLAKE3 input then gives the same digest.
Any unsupported term, ambiguous branch, modulo crossing or row boundary
abandons the entire nonce and uses the strict digest. This argument does not
cover approximate nonlinear functions, altered operation order, other
floating-point modes or an unverified GPU implementation.

## Build and reproduction

The probe uses GCC 16.2.0 on x86-64 Windows with
`-fno-fast-math -ffp-contract=off -frounding-math -fno-builtin`. The
Core and OpenLibm pins and the executable, compiler, cache and archive hashes
are recorded in the manifest. The OpenLibm archive was built using the
portable C source tree. The [build audit](gpu-throughput-stage5-build-audit-20261223.json)
records 473 identical tracked files and one modified `CMakeLists.txt` that
selects portable C in place of assembly. The build cache identifies the
compiler and source directory. The audit compares the current files and
records the archive and build metadata identities.

Configure and build with the existing pinned checkouts and archive on this
host. The commands below use PowerShell.

~~~powershell
cmake -S tools/research -B build/gpu-throughput-20261223/q28-build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=D:/Dev/msys64/ucrt64/bin/gcc.exe `
  -DPEPEPOW_CORE_SOURCE_DIR=D:/Dev/pepepow-deps/PePe-core `
  -DPEPEPOW_OPENLIBM_SOURCE_DIR=D:/Dev/pepepow-deps/openlibm `
  -DPEPEPOW_OPENLIBM_LIBRARY=D:/Dev/pepepow-deps/openlibm-purec-build/libopenlibm.a
cmake --build build/gpu-throughput-20261223/q28-build
python -B -m unittest discover -s tests -p 'test_q28*.py'
~~~

The runner requires a captured manifest and a new output directory. Use the
manifest above for the recorded artifacts, or capture a new manifest with
`gpu_throughput_manifest.py capture --help` after rebuilding. The commands
below verify the recorded source and artifacts before and after execution.
The compiler directory must be on `PATH` for its runtime libraries.

~~~powershell
python -B tools/research/q28_run.py --mode holdout `
  --manifest build/gpu-throughput-20261223/q28-manifest.json `
  --output-dir build/gpu-throughput-20261223/q28-holdout-new
python -B tools/research/q28_run.py --mode frozen `
  --manifest build/gpu-throughput-20261223/q28-manifest.json `
  --output-dir build/gpu-throughput-20261223/q28-frozen-new
~~~

Eight Python tests cover interval boundaries, exceptional values, synthetic
binary64 rows, schedules and report validation. Nine invalid native command
lines exited 64, and an existing output file was preserved. No GPU workload,
pool connection or production consensus change occurred in this stage.

## Remaining work

A GPU implementation would need the same term semantics and a verified
whole-nonce strict fallback. Its full-digest and target recall tests must run
under a newly agreed GPU budget. Measure fallback cost and the stage 2 and 3
paired and session criteria before a recommendation. Stage 4 hardware
counters and corrected-binary session measurements also remain pending.
The strict default, formal gates and distribution HOLD are unchanged.
