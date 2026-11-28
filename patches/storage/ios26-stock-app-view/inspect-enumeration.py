#!/usr/bin/env python3
"""Decode passive native enumeration counters from one boot's CDC archive."""
import argparse
import hashlib
import json
from pathlib import Path
import re

ACTORS = ('lsd', 'installd', 'houji-system-apps', 'other')
STAGES = ('bulk_return', 'fallback_lookup_error', 'fallback_attributes_error', 'getdirentries_backend')
FIELDS = ('calls', 'errors', 'empty_success', 'units', 'first_errno',
          'request_mask', 'filesystem_mask', 'entry_name_mask', 'last_pid')


def inspect(raw, tag):
    if len(raw) > 16 * 1024 * 1024 or not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('Invalid boot identity or archive size')
    if set(re.findall(rb'^K80 GPU PROGRESS ([0-9a-f]{32}) ', raw, re.M)) != {tag.encode()}:
        raise ValueError('Archive does not identify only this boot')
    latest, rows, seen = {}, [], set()
    transfer = -1
    for line in raw.splitlines():
        if line.startswith(b'K80 CAD571 '):
            transfer = int(line.split()[2])
        if not line.startswith(b'K80 ENUM '):
            continue
        match = re.fullmatch(rb'K80 ENUM (\d+) (\d+) (\d+)/(\d+)/(\d+)/(\d+)/(\d+)/([0-9a-f]{8})/([0-9a-f]+)/([0-9a-f]+)/(\d+)', line)
        if not match:
            raise ValueError('Malformed directory observation')
        sequence, slot = map(int, match.groups()[:2])
        if sequence != transfer or not 0 <= slot < 16 or slot // 4 != sequence % 4 or (sequence, slot) in seen:
            raise ValueError('Directory observation transfer or bucket differs')
        seen.add((sequence, slot))
        words = [int(v, 16 if 5 <= i <= 7 else 10) for i, v in enumerate(match.groups()[2:])]
        if not words[0] or any(v > 0xffffffff for v in words) or words[6] & ~3 or words[7] & ~15:
            raise ValueError('Directory observation range differs')
        old = latest.get(slot)
        if old and (any(words[i] < old['values'][i] for i in range(4)) or
                    any(old['values'][i] & ~words[i] for i in range(5, 8)) or
                    (old['values'][4] and words[4] != old['values'][4])):
            raise ValueError('Directory counters regressed or first error changed')
        row = dict(transfer=sequence, slot=slot, actor=ACTORS[slot // 4], stage=STAGES[slot % 4],
                   units_kind='bytes' if slot % 4 == 3 else 'entries',
                   counters=dict(zip(FIELDS, words)), values=words)
        latest[slot] = row
        rows.append(row)
    return dict(boot_tag=tag, samples=rows, latest=list(latest.values()),
                unobserved_slots=[i for i in range(16) if i not in latest],
                limitation='Per-field atomic aggregates; absence is not proof the syscall was never called. '
                           'This decoder does not itself certify transport completion or Recovery.')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('raw', type=Path)
    parser.add_argument('--boot-tag', required=True)
    args = parser.parse_args()
    raw = args.raw.read_bytes()
    result = inspect(raw, args.boot_tag)
    result['serial'] = dict(path=str(args.raw.resolve()), sha256=hashlib.sha256(raw).hexdigest())
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
