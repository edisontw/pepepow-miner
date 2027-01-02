"""Non-authorizing GPU client policy evaluation over captured observations."""

from datetime import datetime
import ntpath
import re
import statistics

KNOWN = {'lockapp.exe', 'tabtip.exe', 'linecall.exe'}


def normalized(path):
    return ntpath.normcase(ntpath.normpath(path or ''))


def expected_publisher(name, path, roots):
    """Recognize only specific local installation locations, with no traversal."""
    if not path or '..' in path.replace('/', '\\').split('\\') or path.startswith('\\\\'):
        return None
    path = normalized(path)
    if name == 'lockapp.exe':
        expected = ntpath.join(roots['windows'], 'SystemApps',
                               'Microsoft.LockApp_cw5n1h2txyewy', 'LockApp.exe')
        return 'Microsoft Corporation' if path == normalized(expected) else None
    if name == 'tabtip.exe':
        expected = ntpath.join(roots['common_files'], 'microsoft shared', 'ink', 'TabTip.exe')
        return 'Microsoft Corporation' if path == normalized(expected) else None
    if name == 'linecall.exe':
        base = normalized(ntpath.join(roots['local_app_data'], 'LINE', 'Data', 'plugin', 'LineCall'))
        match = re.fullmatch(re.escape(base) + r'\\[0-9]+(?:\.[0-9]+){1,3}\\linecall\.exe', path)
        return 'LY Corporation' if match else None
    return None


def verified(client, roots):
    name = (client.get('name') or '').lower()
    path = client.get('path')
    publisher = expected_publisher(name, path, roots)
    signature = client.get('signature') or {}
    subject = signature.get('subject') or ''
    organizations = re.findall(r'(?:^|,\s*)O=([^,]+)(?=,|$)', subject, re.IGNORECASE)
    raw_name = ntpath.basename(client.get('nvidia_name') or '').lower()
    try:
        created = datetime.fromisoformat((client.get('created_utc') or '').replace('Z', '+00:00'))
        valid_time = created.tzinfo is not None
    except (ValueError, TypeError):
        valid_time = False
    return bool(publisher and valid_time and not client.get('identity_errors')
                and normalized(ntpath.basename(path or '')) == name
                and raw_name in (name, '[insufficient permissions]')
                and normalized(client.get('resolved_path')) == normalized(path)
                and normalized(signature.get('path')) == normalized(path)
                and signature.get('status') == 'Valid'
                and '\\' not in subject and '"' not in subject
                and len(organizations) == 1 and organizations[0].casefold() == publisher.casefold()
                and re.fullmatch(r'[0-9a-fA-F]{64}', signature.get('sha256') or '')
                and re.fullmatch(r'[0-9a-fA-F]{40}', signature.get('thumbprint') or ''))


def identity_key(client):
    sig = client.get('signature') or {}
    return (client.get('name'), normalized(client.get('path')), client.get('created_utc'),
            sig.get('sha256'), sig.get('thumbprint'))


def evaluate(samples, roots):
    """Evaluate a complete window. No result authorizes GPU work."""
    reasons, events, by_pid = [], [], {}
    if not samples:
        return {'action': 'hold', 'reasons': ['empty_window'], 'clients': {}, 'events': []}
    duration = samples[-1]['at'] - samples[0]['at']
    gaps = [b['at'] - a['at'] for a, b in zip(samples, samples[1:])]
    if duration < 30 or not gaps or min(gaps) <= 0 or max(gaps) > 5:
        reasons.append('incomplete_sampling_coverage')
    if any(not s.get('ok') for s in samples):
        reasons.append('query_failure')
    if len({s.get('gpu_uuid') for s in samples}) != 1 or not samples[0].get('gpu_uuid'):
        reasons.append('gpu_identity_changed_or_missing')
    if len({s.get('target_luid') for s in samples}) != 1 or not samples[0].get('target_luid'):
        reasons.append('target_adapter_mapping_changed_or_missing')
    utilizations = [s.get('utilization') for s in samples]
    if any(type(v) is not int or not 0 <= v <= 100 for v in utilizations):
        reasons.append('invalid_utilization')
    else:
        if statistics.mean(utilizations) > 20:
            reasons.append('idle_average_above_20')
        high = None
        for sample, value in zip(samples, utilizations):
            high = (sample['at'] if high is None else high) if value > 35 else None
            if high is not None and sample['at'] - high >= 5:
                reasons.append('utilization_above_35_sustained')
                break
    previous = {}
    for index, sample in enumerate(samples):
        current = sample.get('clients', {})
        for pid in previous.keys() - current.keys():
            events.append({'sample': index, 'pid': pid, 'event': 'disappeared'})
        for pid, client in current.items():
            key = identity_key(client)
            activity = any(e['utilization'] > 0 for e in client.get('engines', []))
            state = (key, activity)
            if pid not in previous or previous[pid] != state:
                events.append({'sample': index, 'pid': pid, 'event':
                               'appeared' if pid not in previous else 'identity_or_activity_changed',
                               'active': activity, 'identity': list(key)})
            by_pid.setdefault(pid, []).append((index, client, activity))
        previous = {pid: (identity_key(c), any(e['utilization'] > 0 for e in c.get('engines', [])))
                    for pid, c in current.items()}
        for engine in sample.get('unmatched_engines', []):
            if engine.get('utilization', 0) > 0:
                reasons.append('unmatched_active_engine')
                break

    results = {}
    for pid, entries in by_pid.items():
        client = entries[-1][1]
        identities = {identity_key(c) for _, c, _ in entries}
        complete = len(entries) == len(samples)
        trusted = all(verified(c, roots) for _, c, _ in entries)
        types = {c.get('nvidia_type') for _, c, _ in entries}
        engines_known = all(c.get('engines') and
            any(e.get('adapter_luid') == samples[index].get('target_luid') for e in c['engines']) and all(
            type(e.get('utilization')) is int and 0 <= e['utilization'] <= 100
            for e in c['engines']) for index, c, _ in entries)
        active = any(active for _, _, active in entries)
        if len(identities) != 1 or not complete or not engines_known:
            category, action = 'ambiguous', 'hold_incomplete_or_changed_identity'
        elif not trusted:
            category = 'unknown_compute' if any(t and 'C' in t for t in types) or active else 'ambiguous'
            action = 'hold_unverified_client'
        elif not types <= {'G', 'C+G'} or len(types) != 1:
            category, action = 'unknown_compute', 'hold_compute_or_type_change'
        elif active:
            category, action = 'known_active_graphics_compute', 'hold_active_client'
        else:
            category = 'known_idle_graphics'
            action = ('hold_unresolved_compute_context' if 'C+G' in types else
                      'hold_line_call_state_unverified' if client.get('name') == 'linecall.exe' else
                      'candidate_for_owner_review')
        if reasons:
            action = 'hold_window_evidence'
        results[pid] = {'name': client.get('name'), 'legacy_kind': client.get('legacy_kind'),
                        'category': category, 'action': action, 'nvidia_types': sorted(t for t in types if t),
                        'observed_active': active, 'complete_window': complete}
    if any(r['action'].startswith('hold') for r in results.values()):
        reasons.append('client_requires_hold')
    return {'action': 'hold' if reasons else 'owner_review_only', 'reasons': sorted(set(reasons)),
            'duration_seconds': duration, 'sample_count': len(samples),
            'sample_average_percent': statistics.mean(utilizations) if all(type(v) is int for v in utilizations) else None,
            'clients': results, 'events': events}
