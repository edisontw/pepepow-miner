# Corrected-helper retry proposal

## Status

The [previous comparison](gpu-throughput-followup-20261223.md) stopped when
an external GPU client appeared. Five of eight profiles completed. The
retained pairs remain evidence for that run only.

The Owner approved the 15-client baseline and a fresh 150-second budget.
Immediately after that approval, the supervisor found that the client list
had changed and aborted before launching any GPU workload. A subsequent
read-only check found 16 stable clients, including three absent from the
approved set, at 0% utilization. No second run was attempted.

The [preflight-stop receipt](gpu-throughput-retry-preflight-stop-20261223.json)
and [approved manifest](gpu-throughput-retry-manifest-20261223.json) record
the attempt and its identities. No profile was written.

Following the Owner's later direction to continue, a new stable background
snapshot was recorded and the corrected-helper comparison completed eight
profiles. See the
[completed comparison](gpu-throughput-corrected-followup-20261223.md).

## Proposed comparison

Run two reversed pairs in each of the one-shot and persistent modes using
the corrected strict and FP64 lookup helpers. Use one worker, 512 nonces
per search, batches of 128 and six-second localhost profiles. Keep the new
run separate from the interrupted run. The proposed maximum is 150 seconds
including supervision and cleanup.

The existing watchdog sets a 110-second worker budget and a 140-second
outer deadline. The supervisor rejects new external client IDs, GPU
identity changes and idle utilization above 11%. It also stops on its
worker deadline. No public pool, clock change or power adjustment is part
of the proposal.

The proposed baseline and verified artifact manifest are under
`build/gpu-throughput-20261223/followup-retry-20261223`. The manifest records
authorization as pending. The watchdog's default invocation only verifies
the manifest and starts no GPU work.

## Decision

The first retry attempt was stopped before GPU work because its approved
background changed. A later comparison completed with a fresh baseline under
the existing cap. Promotion remains NO-GO while broader performance evidence
and hardware profiling are open.
