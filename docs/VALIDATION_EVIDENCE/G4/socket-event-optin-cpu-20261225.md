# Stage 9 socket wait opt-in CPU validation

## Scope

The live CLI accepts `--socket-wait poll|event`. Poll remains the default.
Event selection accepts only the literal IPv4 address `127.0.0.1` for both
primary and fallback endpoints. Windows registers events after handshake.
Linux retains its existing poll path and reports `unsupported_platform` for
an event request. No public endpoint or GPU was used in these checks.

Windows setup and reset failures emit `socket_wait_fallback` with the stage
and error code. The session detaches the event before switching to poll. If
detachment fails, the session closes instead of reusing the socket. A successful
selection emits `socket_wait_selected` once per connection. The worker is
joined before the wait object can be reset or destroyed. Runtime socket errors
continue through the existing disconnect and reconnect path.

## Results

| Platform | CPU-only checks | Result |
| --- | --- | --- |
| Windows native, GCC 16.2 | Root CTest suite excluding `live_pool_miner_cuda_product_loopback` | 16/16 passed |
| Windows native, GCC 16.2 | Standalone `socket-search-wait`, `search-completion` | 2/2 CTest passed |
| WSL Ubuntu 24.04, GCC 13.3 | Root CTest suite excluding `live_pool_miner_cuda_product_loopback` | 15/15 passed |

The loopback test covers default and explicit poll, event selection, rejected
primary and fallback addresses, subscribe and authorize failure, job replacement,
disconnect and reconnect, and cooperative stop. Windows also tests injected
completion creation, read-event creation, registration and reset failures. The
test-only executable enables the injection hooks. The normal binaries do not.
The native wait test checks completion, readiness, stale notification, peer
close, bounded idle waits and process handle counts across repeated setup and
cleanup. These checks cannot establish the absence of every OS-level leak or
prove freedom from all scheduling races.

Builds used pinned Core `bc08108ceccd957c79040dc7fedc1d56d8d47f97` and
OpenLibm `9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d`. Build trees and
temporary test data are under `build/stage9-20261225/` on D. The Linux static
OpenLibm archive was built from the existing pinned checkout. Windows used the
existing compatible static archive. No GPU validation was repeated. The prior
[batch 256 evidence](socket-event-stability-gpu-20261225.md) applies to the
research binary and does not establish throughput for this new CLI integration.
