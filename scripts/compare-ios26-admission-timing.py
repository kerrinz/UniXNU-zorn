#!/usr/bin/env python3
"""Replay the matched DSI successor-slot control and candidate."""

import argparse
import json
from pathlib import Path
import runpy


SCRIPTS = Path(__file__).resolve().parent
CONTROL = 398
CANDIDATE = 397
METRICS = ('request_to_admission', 'admission_to_DSI', 'request_to_DSI')


def load_pair(base, window, pair):
    require, pinned = base['require'], base['pinned_json']
    require((pair['control_version'], pair['candidate_version']) == (CONTROL, CANDIDATE),
            'Expected v398 control and v397 successor-slot candidate')
    control, candidate = [pinned(pair['release_artifact_reviews'][f'v{v}']) for v in (CONTROL, CANDIDATE)]
    disabled, enabled = [pinned(row['inputs']['candidate_record']) for row in (control, candidate)]
    require(disabled['baseline']['sha256'] == candidate['inputs']['candidate_record']['sha256']
            and disabled['DSI_successor_slot_enabled'] is False
            and pair['comparison']['software_refresh_hz'] == disabled['mode_default_hz']
            == enabled['mode_default_hz'] == 120
            and control['inputs']['boot']['sha256'] != candidate['inputs']['boot']['sha256']
            and all(control[key] == candidate[key] for key in window['SHARED_REVIEW'])
            and all(control['inputs'][key]['sha256'] == candidate['inputs'][key]['sha256']
                    for key in window['SHARED_INPUT']),
            'The admission pair has different boot inputs or no disabled control')
    identities = {v: base['capture_identity'](pair, v) for v in (CONTROL, CANDIDATE)}
    limits = candidate['evidence_window']
    require(pair['comparison']['fixed_window_us'] == limits['fixed_comparison_us'] == 250_000
            and limits['attempts_limit'] == 32
            and limits['live_scanout_us'] == 500_000, 'Unexpected DSI observation bounds')
    return identities, limits


def replay(base, window, admission, raw, identity, limits):
    tag, te = identity['boot_tag'], identity['live_te']
    measurement = admission['inspect'](raw, tag, te)
    clean = admission['without_admission'](raw, measurement['progress_frames'])
    outcome = window['replay'](base, clean, identity, limits)
    if outcome['observation_packets_complete']:
        physical = base['without_early_field'](clean, measurement['progress_frames'])
        report, _ = base['inspect_progress'](physical, tag, identity['program_tag'],
                                             identity['wire_schema'], early_touch=True)
        full = report['physical313'][0].get('panel_timing', {}).get('live_scanout')
        if full is not None and measurement['records'] is not None:
            measurement = admission['inspect'](raw, tag, te, full=dict(boot_tag=tag, live_scanout=full))
    rows = measurement['records']
    if identity['version'] == CONTROL and any(row.get('used_DSI_successor_slot') for row in rows or ()):
        raise ValueError('Disabled control reports admission into the DSI successor slot')
    timed = None
    if rows is not None and outcome['fixed_250ms'] is not None and not outcome['terminal_panic_observed']:
        end = outcome['coverage']['begin_uptime_us'] + limits['fixed_comparison_us']
        within = [row for row in rows if row['completed_us'] <= end]
        base['require'](len(within) == outcome['fixed_250ms']['confirmed_DSI_swaps'],
                        'Admission and DSI completion counts differ in the comparison window')
        observed = [row for row in within if 'admitted_us' in row]
        percentile = base['latency_percentiles']
        timed = dict(completions=len(within), samples=len(observed), missing=len(within) - len(observed),
                     extra_slot=sum(row['used_DSI_successor_slot'] for row in observed),
                     request_to_admission=percentile([r['request_to_admitted_us'] for r in observed]),
                     admission_to_DSI=percentile([r['completed_us'] - r['admitted_us'] for r in observed]),
                     request_to_DSI=percentile([r['completed_us'] - r['requested_us'] for r in observed]))
    outcome.update(admission_copies=measurement['copies_received'],
                   admission_full_cross_checked=measurement['full_scanout_cross_checked'],
                   fixed_250ms_admission=timed, CDC=dict(bytes=len(raw), sha256=base['sha256'](raw)))
    return outcome


def compare(control, candidate):
    before, after = [item['fixed_250ms_admission'] for item in (control, candidate)]
    if before is None or after is None:
        return None
    if before['missing'] or after['missing'] or not before['samples'] or not after['extra_slot']:
        return None
    return dict(DSI_confirmed_completion_count=after['completions'] - before['completions'],
                delta_us={metric: {key: after[metric][key] - before[metric][key]
                                   for key in ('p50_us', 'p95_us', 'p99_us', 'max_us')}
                          for metric in METRICS})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('control_cdc', type=Path)
    parser.add_argument('candidate_cdc', type=Path)
    args = parser.parse_args()
    base = runpy.run_path(str(SCRIPTS/'analyze-ios26-render-capture.py'))
    window = runpy.run_path(str(SCRIPTS/'analyze-ios26-render-window.py'))
    admission = runpy.run_path(str(SCRIPTS/'inspect-ios26-admission-timing.py'))
    try:
        pair_raw = base['read'](args.pair, 2 * 1024 * 1024)
        identities, limits = load_pair(base, window, json.loads(pair_raw))
        reports = [replay(base, window, admission, base['read'](path, base['WIRE_LIMIT']),
                          identities[v], limits)
                   for v, path in ((CONTROL, args.control_cdc), (CANDIDATE, args.candidate_cdc))]
        result = dict(pair_sha256=base['sha256'](pair_raw), control=reports[0], candidate=reports[1],
                      fixed_250ms_candidate_minus_control=compare(*reports),
                      same_scene_verified=False, recovery_verified=False, physical_screen_fps=None,
                      phone_access=False)
    except (ValueError, OSError, TypeError, KeyError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
