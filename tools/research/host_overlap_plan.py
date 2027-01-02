"""CPU-only timing model for bounded host preparation overlap. No CUDA calls."""

import argparse
from dataclasses import asdict, dataclass
import json


@dataclass(frozen=True)
class Batch:
    index: int
    prepare_start: int
    prepare_end: int
    dispatch_start: int | None
    device_start: int | None
    device_end: int | None
    result_eligible: bool


def plan(batches, prepare_us, dispatch_us, device_us, slots=1, invalidate_us=None):
    """Model one device request and at most one host-prepared successor.

    All durations are hypothetical microseconds. Invalidation represents a job
    replacement or cancellation. In-flight operations drain before slot reuse.
    """
    values = (batches, prepare_us, dispatch_us, device_us, slots)
    if (any(type(v) is not int for v in values) or not 1 <= batches <= 10000 or
            min(prepare_us, dispatch_us) < 0 or device_us <= 0 or slots not in (1, 2) or
            (invalidate_us is not None and (type(invalidate_us) is not int or invalidate_us < 0))):
        raise ValueError('Invalid bounded timing parameters')
    trace = []
    previous_start = previous_end = 0
    drained = 0
    idle = 0
    for index in range(batches):
        prep_start = previous_start if slots == 2 and index else previous_end
        if invalidate_us is not None and prep_start >= invalidate_us:
            break
        prep_end = prep_start + prepare_us
        drained = max(drained, prep_end)
        dispatch_start = max(prep_end, previous_end)
        enqueue = dispatch_start + dispatch_us
        if invalidate_us is not None and enqueue >= invalidate_us:
            # Recheck generation immediately before enqueue. No stale launch.
            if dispatch_start < invalidate_us:
                drained = max(drained, enqueue)
            trace.append(Batch(index, prep_start, prep_end, None, None, None, False))
            break
        end = enqueue + device_us
        if index:
            idle += enqueue - previous_end
        eligible = invalidate_us is None or end < invalidate_us
        trace.append(Batch(index, prep_start, prep_end, dispatch_start, enqueue, end, eligible))
        drained = max(drained, end)
        previous_start, previous_end = enqueue, end
    return {'trace': trace, 'inter_batch_idle_us': idle, 'drained_us': drained,
            'cancel_drain_us': max(0, drained - invalidate_us) if invalidate_us is not None else None}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--batches', type=int, default=8)
    parser.add_argument('--prepare-us', type=int, default=3000)
    parser.add_argument('--dispatch-us', type=int, default=500)
    parser.add_argument('--device-us', type=int, default=26000)
    parser.add_argument('--invalidate-us', type=int)
    args = parser.parse_args()
    try:
        results = {str(slots): plan(args.batches, args.prepare_us, args.dispatch_us,
                                    args.device_us, slots, args.invalidate_us) for slots in (1, 2)}
    except ValueError as error:
        parser.error(str(error))
    for result in results.values():
        result['trace'] = [asdict(batch) for batch in result['trace']]
    print(json.dumps(results, indent=2))


if __name__ == '__main__':
    main()
