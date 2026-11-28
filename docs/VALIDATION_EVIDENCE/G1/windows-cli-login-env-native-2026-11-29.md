# Windows Native CLI Login Environment Validation

Date: 2026-11-29 (Asia/Taipei)

## Scope

This run validates the live CLI login-source contract on native Windows and
WSL/Linux after adding `--login-env ENVIRONMENT_VARIABLE`. The test uses only
loopback mock Stratum servers and synthetic login values. It does not connect
to a public pool, submit a real share, or use a physical GPU.

## Windows build diagnosis

The native build initially failed while compiling both live-miner targets. The
GCC driver exited with code 1 and no diagnostic. A minimal C++ smoke compile
failed the same way, so the first failure was not specific to the miner source.
Launching the compiler frontend directly returned Windows status
`-1073741515` (`0xC0000135`).

`ldd` on
`D:/Dev/msys64/ucrt64/lib/gcc/x86_64-w64-mingw32/16.2.0/cc1plus.exe` reported
these UCRT runtime dependencies as unresolved: `libgmp-10.dll`, `libisl-23.dll`,
`libmpc-3.dll`, `libmpfr-6.dll`, `libwinpthread-1.dll`, `libz-1.dll`, and
`libzstd.dll`. The DLL files were present in `D:/Dev/msys64/ucrt64/bin`, but
that directory was absent from the process `PATH`.

Prepending `D:/Dev/msys64/ucrt64/bin` and `D:/Dev/msys64/usr/bin` to the
PowerShell process `PATH` resolved the frontend dependencies. The same minimal
compile then exited 0, and the existing `build/heartbeat-round11` CMake cache
successfully built `pepepow-live-miner` and `pepepow-live-cpu-miner`. No CMake
cache edit or dependency installation was needed. The root cause was the
toolchain runtime DLL search path, not a stale CMake cache, absent package, or
source compatibility error.

## CLI contract results

With the corrected process `PATH`, native Windows CTest ran:

```text
ctest --test-dir build/heartbeat-round11 -R live_pool_miner --output-on-failure
100% tests passed, 0 tests failed out of 2
```

WSL/Linux CTest ran the same two tests:

```text
ctest --test-dir build/wsl-round15/miner-build -R live_pool_miner --output-on-failure
100% tests passed, 0 tests failed out of 2
```

The shared loopback contract verifies that:

- The existing `--login` route still authorizes and submits through the CUDA
  candidate loopback fixture.
- `--login-env` reads a set environment variable and its value does not appear
  in CLI output or JSONL events.
- An unset variable, an empty variable, or a malformed variable name is
  rejected before connecting.
- A nonempty login containing a control character is rejected before
  connecting, and the synthetic value is absent from stdout and stderr.
- Supplying both `--login` and `--login-env` is rejected as invalid input; there
  is no precedence rule.
- The empty-value failure does not reveal the environment variable name or any
  login value in CLI output.

These are CPU/mock-engine loopback tests. The CUDA product loopback uses the
existing mock engine; this run does not provide physical-GPU evidence.

## Limitations

This test run used a process-local `PATH` adjustment and did not change the
machine-wide environment. It is Windows UCRT GCC evidence, not an MSVC build.
The WSL run is not native Linux hardware validation. Real POOL/SOLO acceptance
remains pending separately.
