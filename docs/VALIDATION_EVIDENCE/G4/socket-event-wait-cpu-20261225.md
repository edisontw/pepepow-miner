# Windows socket-event wait research

The completion-condition candidate improved short whole-session throughput,
but the CPU loopback job-update probe observed an approximately 9 ms median
cancel delay. The baseline was below 1 ms. A separate Windows research target
now waits on both a socket-read event and a worker-completion event.

`PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH=ON` builds
`pepepow-socket-event-research-miner`. It inherits the loopback-only endpoint
restriction. The socket must be nonblocking and have one reader. The session
owns the event handles and joins each worker before resetting them. A
previously signaled socket event is checked against current readiness before
reading. Ordinary miner targets retain their existing wait paths.

## CPU results

| Windows loopback measurement | Baseline | Condition | Socket event |
| --- | ---: | ---: | ---: |
| Cancel observation median, 20 updates | 0.811 ms | 9.378 ms | 0.780 ms |
| Cancel observation p95 | 0.972 ms | 10.245 ms | 0.913 ms |
| Stop to process exit | 29.9 ms | 43.3 ms | 32.1 ms |

The socket-event target improved whole-session CPU throughput by a median
16.67% in two reversed two-second pairs. Active throughput changed by
−0.55%. The condition target gained 17.98% whole-session throughput in the
same comparison. These short tests do not establish GPU performance.

The synthetic Windows probe also exercised worker completion and socket
arrival separately. Socket-event median observation delays were approximately
0.012 ms for completion and 0.056–0.066 ms for network arrival. The native
loopback suite, mock-engine replacement and reconnect tests passed. Two
native CTest checks and eight Python research tests passed.

The [machine-readable evidence](socket-event-wait-cpu-20261225.json) records
source, binary and profile hashes. Raw records remain under the host's
`build/stage8-20261225` directory. The measurements include external event
delivery and scheduling. Production traffic and GPU behavior remain untested.

## Next validation

Compare the baseline and socket-event target with the same strict CUDA helper
at batch sizes 64, 128 and 256. The existing extended runner accepts the new
target as its candidate. This candidate needs its own explicit Owner approval
for a bounded GPU run. Retain the condition result for comparison and keep all
defaults unchanged. Stage 7 remains NO-GO.
