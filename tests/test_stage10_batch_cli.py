"""Windows CLI opt-in checks using an empty local listener, without issuing work."""

import sys

from test_stage9_batch_cli import check

miner = sys.argv[1]
for batch, mode, accepted in (
        (256, "persistent", True), (512, "persistent", True),
        (1024, "persistent", True), (257, "persistent", False),
        (1025, "persistent", False), (512, "one-shot", False)):
    check(miner, batch, mode, accepted)
print("Stage 10 Windows batch CLI policy passed without issuing work")
