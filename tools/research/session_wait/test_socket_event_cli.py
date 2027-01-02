"""Check research CLI isolation without starting a search or using a GPU."""

import socket
import subprocess
import sys


def main(binary: str, production_binary: str) -> None:
    def run(*args: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run([binary, *args], capture_output=True, text=True, timeout=4)

    help_result = run("--mine", "--help")
    if (help_result.returncode != 0 or "Research mode accepts only" not in help_result.stdout
            or "public TCP" in help_result.stdout):
        raise AssertionError("Research help must describe the loopback restriction")
    production_help = subprocess.run([production_binary, "--mine", "--help"],
                                     capture_output=True, text=True, timeout=4)
    if (production_help.returncode != 0 or "Explicit live mode" not in production_help.stdout
            or "Research mode accepts only" in production_help.stdout):
        raise AssertionError("Production help must remain independent of the research target")

    common = ["--login", "mock-wallet.worker", "--extranonce2", "00000000",
              "--mode", "POOL", "--threads", "1", "--responses", "1",
              "--max-runtime-seconds", "10"]
    # Reserve a loopback port without listening. Even a regression cannot reach a pool.
    with (socket.socket(socket.AF_INET, socket.SOCK_STREAM) as reserved,
          socket.socket(socket.AF_INET, socket.SOCK_STREAM) as rejected_port):
        reserved.bind(("127.0.0.1", 0))
        rejected_port.bind(("127.0.0.2", 0))
        port = reserved.getsockname()[1]
        allowed = f"stratum+tcp://127.0.0.1:{port}"
        rejected = f"stratum+tcp://127.0.0.2:{rejected_port.getsockname()[1]}"
        cases = [
            ["--endpoint", rejected],
            ["--endpoint", allowed, "--fallback-endpoint", rejected, "--retries", "1"],
        ]
        for args in cases:
            result = run("--mine", *args, *common)
            if result.returncode != 2 or "Invalid live-mining arguments" not in result.stderr:
                raise AssertionError(f"Endpoint was not rejected during parsing: {result}")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
