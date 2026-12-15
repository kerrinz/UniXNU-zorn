#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Recompute r345 (full reads) and r344 (skip invalid legacy entries).

The two logs contain action counters only. The results describe copy and
counter activity, not actual DPU latches. No speedup is asserted by the test.
"""
from pathlib import Path
import runpy

root = Path(__file__).resolve().parents[3]
summarize = runpy.run_path(str(root / 'scripts/analyze-zorn-swipe-bench.py'))['summarize']


def load(rev):
    path = root / f'docs/evidence/k80-r{rev}-swipe-2026-12-12.txt'
    result = summarize(path.read_text())
    assert result['valid'] and result['lock']['dark_and_idle']
    assert result['scored']['runs'] == 12
    lines = [line for line in path.read_text().splitlines() if line.startswith('K80 SWIPE ')]
    assert len(lines) == 13
    for line, row in zip(lines, result['rows'], strict=True):
        stream = row['stream']
        raw = list(map(int, line.split(' stream=')[1].split('/')))
        assert raw == list(stream.values()) and len(raw) == 13
        assert stream['samples'] + stream['unknown'] == row['clock']['gate_samples']
        assert stream['calls'] == stream['legacy'] == 8 * stream['samples']
        assert stream['peers'] == 23 * stream['calls']
        assert stream['skipped'] == (21 if rev == 344 else 0) * stream['calls']
    return result


def metric(g):
    scan = g['scan']
    assert scan['outputs'] == dict(copied=g['frames'], direct=0)
    assert scan['pairs'] == g['frames'] - g['runs']
    count = g['frames'] - scan['same']
    assert scan['copy_scan_buckets'] == dict(count=count, per_second=round(1e6 * count / g['wall_us'], 2))
    stream, clock = scan['stream'], scan['clock']
    samples = stream['samples']
    n = clock['gate_samples']
    assert samples + stream['unknown'] == n
    def mean_ms(total, pairs):
        return round(total / (1000 * pairs), 4) if pairs else None
    return [g['wall_fps'], scan['copy_scan_buckets']['per_second'], g['long_pct'], g['top_pct'],
            samples, n, mean_ms(clock['restore_us'], n), mean_ms(clock['select_us'], n),
            *[mean_ms(stream[k], samples) for k in ('restore_routes_us', 'select_routes_us',
              'before_routes_us', 'walk_us', 'after_routes_us')]]


off, on = load(345), load(344)
for x, y in zip(off['rows'][1:], on['rows'][1:], strict=True):
    assert all(x[k] == y[k] for k in ('id', 'phase', 'reports'))
    assert abs(x['ms'] - y['ms']) <= 10
print('phase reads copies/s occupied_scans/s long% top% covered total '
      'restore_ms select_ms route_restore_ms route_select_ms before_ms walk_ms after_ms')
for phase in ('left', 'right', 'notification', 'control', 'scored'):
    for result, label in ((off, 'full'), (on, 'reduced')):
        g = result['scored'] if phase == 'scored' else result['by_phase'][phase]
        print(phase, label, *metric(g))
