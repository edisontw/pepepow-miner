# v0.1.4 Mock IPC Contract Prototype

This standard-library Python prototype exercises process and framing contracts without CUDA, a pool, or miner integration. It is opt-in test infrastructure; it does not implement or claim a persistent CUDA engine. The existing one-shot CUDA path remains the production default and correctness baseline.

Run on Windows or Linux with Python 3.10+:

```text
python -m unittest discover -s tests -p "test_v014_mock_ipc.py" -v
```

The mock uses a four-byte big-endian length prefix followed by a UTF-8 JSON object. The maximum body is 1 MiB. Protocol frames use child stdout only; diagnostics use child stderr. The search worker runs independently from the command reader so a cancellation frame can be received while a mock search is active.

The CPU recheck API requires a caller-supplied full-digest function and target predicate. The tests use synthetic digest callbacks; they do not validate HooHash, CUDA output, or consensus behavior.
