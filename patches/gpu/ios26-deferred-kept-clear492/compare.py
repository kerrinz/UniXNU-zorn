#!/usr/bin/env python3
"""Compare the v490/v492 live presenter and kept-surface cleanup."""
import json
from pathlib import Path
import runpy
import sys

HERE = Path(__file__).resolve().parent
baseline_tools = runpy.run_path(str(HERE.with_name('ios26-logical-direct-source490') / 'compare.py'))


def compare(before, after):
    baseline, old = baseline_tools['checked'](before, 490)
    trial, new = baseline_tools['checked'](after, 492)
    if (new['baseline']['sha256'] != baseline['candidate']['sha256']
            or old['original_root_sha256'] != new['original_root_sha256']
            or old['live_te'] != new['live_te'] or old['long_dsi_duration_us'] != new['long_dsi_duration_us']):
        raise ValueError('Candidates do not share the reviewed display profile and root')
    before_metrics, after_metrics = (baseline_tools['metrics'](r) for r in (baseline, trial))
    for report, metrics in ((baseline, before_metrics), (trial, after_metrics)):
        if metrics['snapshots'] or metrics['snapshot_bytes']:
            raise ValueError('Expected direct-source rendering in both runs')
        gap = report['presenter_gap']['session']
        metrics['synchronous_kept_clear_us'] = gap['parts_us']['clear_kept']
        metrics['mean_synchronous_kept_clear_us'] = gap['parts_us']['clear_kept'] / gap['gaps']
    if not before_metrics['synchronous_kept_clear_us'] or after_metrics['synchronous_kept_clear_us']:
        raise ValueError('Expected the measured synchronous versus deferred cleanup contrast')
    return dict(v490=before_metrics, v492=after_metrics, matched_workload=False,
                physical_UI_fps_measured=False, allocator_clear_time_measured=False)


if __name__ == '__main__':
    if len(sys.argv) != 3:
        raise SystemExit('Usage: compare.py v490/evidence-verified.json v492/evidence-verified.json')
    print(json.dumps(compare(*(Path(p) for p in sys.argv[1:])),indent=2))
