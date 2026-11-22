#!/usr/bin/env python3
"""Compare the v490/v491 direct-scanout runs under their exact boot identities."""
import json
from pathlib import Path
import runpy
import sys

HERE = Path(__file__).resolve().parent
baseline_tools = runpy.run_path(str(HERE.with_name('ios26-logical-direct-source490') / 'compare.py'))


def compare(before, after):
    baseline, old = baseline_tools['checked'](before, 490)
    trial, new = baseline_tools['checked'](after, 491)
    if (new['baseline']['sha256'] != baseline['candidate']['sha256']
            or old['original_root_sha256'] != new['original_root_sha256']
            or old['live_te'] != new['live_te'] or old['long_dsi_duration_us'] != new['long_dsi_duration_us']):
        raise ValueError('Candidates do not share the reviewed display profile and root')
    reference, successor = (baseline_tools['metrics'](result) for result in (baseline, trial))
    if any(run['snapshots'] or run['snapshot_bytes'] for run in (reference, successor)):
        raise ValueError('Expected the direct source path in both runs')
    return dict(v490=reference, v491=successor, matched_workload=False, physical_UI_fps_measured=False)


if __name__ == '__main__':
    if len(sys.argv) != 3:
        raise SystemExit('Usage: compare.py v490/evidence-verified.json v491/evidence-verified.json')
    print(json.dumps(compare(*(Path(p) for p in sys.argv[1:])),indent=2))
