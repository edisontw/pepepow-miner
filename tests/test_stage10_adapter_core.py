"""Run the CPU-only adapter against the frozen independent chain KAT."""

import json
import subprocess
import sys
from pathlib import Path

fixture = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
for offset, digest in enumerate(fixture["candidate_digests_raw_hex"]):
    subprocess.run([*sys.argv[2:], fixture["expected_header_hex"], digest,
                    str(fixture["start_nonce"] + offset)], check=True, timeout=45)
