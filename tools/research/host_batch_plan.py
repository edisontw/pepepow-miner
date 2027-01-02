"""CPU-only planning model for bounded logical GPU batches. No device access."""

import argparse
from dataclasses import asdict, dataclass
import json

MAX_NONCES = 1 << 32
PHYSICAL_LIMIT = 256
LOGICAL_SIZES = (256, 512, 1024)


@dataclass(frozen=True)
class Generation:
    connection: int
    job: int


@dataclass(frozen=True)
class Slice:
    start: int
    count: int
    generation: Generation


def plan_window(start: int, count: int, logical_size: int, generation: Generation) -> tuple[Slice, ...]:
    """Partition one logical window without crossing the uint32 nonce boundary."""
    if logical_size not in LOGICAL_SIZES or not 0 < count <= logical_size:
        raise ValueError("Invalid logical window")
    if not 0 <= start < MAX_NONCES or count > MAX_NONCES - start:
        raise ValueError("Nonce range would wrap")
    return tuple(Slice(start + offset, min(PHYSICAL_LIMIT, count - offset), generation)
                 for offset in range(0, count, PHYSICAL_LIMIT))


def eligible(work: Slice, current: Generation, cancelled: bool) -> bool:
    """Check before dispatch and again before considering any result for submission."""
    return not cancelled and work.generation == current


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--start", type=lambda value: int(value, 0), default=0)
    parser.add_argument("--logical-size", type=int, choices=LOGICAL_SIZES, default=512)
    parser.add_argument("--count", type=int)
    args = parser.parse_args()
    try:
        slices = plan_window(args.start, args.count if args.count is not None else args.logical_size,
                             args.logical_size, Generation(1, 1))
    except ValueError as error:
        parser.error(str(error))
    print(json.dumps([asdict(part) for part in slices], indent=2))


if __name__ == "__main__":
    main()
