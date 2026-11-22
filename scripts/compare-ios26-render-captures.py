#!/usr/bin/env python3
"""Compare the bounded render phases of two pinned K80 CDC archives."""

import argparse
from decimal import InvalidOperation
import json
from pathlib import Path
import runpy


SCRIPTS = Path(__file__).resolve().parent
VERSIONS = (391, 392)
PERCENTILES = ('p50_us', 'p95_us', 'p99_us', 'max_us')


def paired_releases(base, window, pair):
    require, pinned = base['require'], base['pinned_json']
    require((pair['control_version'], pair['candidate_version']) == VERSIONS, 'Expected v391 and v392')
    control, candidate = (
        pinned(pair['release_artifact_reviews'][f'v{version}']) for version in VERSIONS)
    old, new = (pinned(review['inputs']['candidate_record']) for review in (control, candidate))
    comparison = pair['comparison']
    require(old['mode_default_hz'] == new['mode_default_hz'] == comparison['software_refresh_hz'] == 120
            and new['baseline']['sha256'] == control['inputs']['candidate_record']['sha256']
            and control['inputs']['boot']['sha256'] != candidate['inputs']['boot']['sha256']
            and all(control[key] == candidate[key] for key in window['SHARED_REVIEW'])
            and all(control['inputs'][key]['sha256'] == candidate['inputs'][key]['sha256']
                    for key in window['SHARED_INPUT'])
            and comparison['menu_sha256'] == candidate['reviewed_MENU']['sha256']
            and comparison['root_sha256'] == candidate['root_image']['sha256'],
            'Expected exact v391 parent and v392 candidate with matching display inputs')
    identities = {version: base['capture_identity'](pair, version) for version in VERSIONS}
    limits = candidate['evidence_window']
    require(limits['live_scanout_us'] == 500_000 and limits['attempts_limit'] == 32
            and limits['fixed_comparison_us'] == comparison['fixed_window_us'] == window['WINDOW'],
            'Unexpected DSI observation bounds')
    return identities, limits


def completed_gpu_phase_deltas(control, candidate):
    first, second = (report['fixed_250ms_phases'] for report in (control, candidate))
    if first is None or second is None:
        return None
    before, after = first['GPU_completed'], second['GPU_completed']
    result = {}
    for phase in ('producer_and_issuer_wait', 'surface_cache_acquire', 'CPU_copy', 'program_to_DSI'):
        left, right = before[phase], after[phase]
        result[phase] = None if left is None or right is None else {
            'control_samples': left['samples'], 'candidate_samples': right['samples'],
            'candidate_minus_control_us': {pct: right[pct] - left[pct] for pct in PERCENTILES},
        }
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--control-screen', type=Path, help='v391 ScreenProbe v3 optical report')
    parser.add_argument('--candidate-screen', type=Path, help='v392 ScreenProbe v3 optical report')
    parser.add_argument('control_cdc', type=Path)
    parser.add_argument('candidate_cdc', type=Path)
    args = parser.parse_args()
    base = runpy.run_path(str(SCRIPTS / 'analyze-ios26-render-capture.py'))
    window = runpy.run_path(str(SCRIPTS / 'analyze-ios26-render-window.py'))
    read = base['read']
    try:
        pair_input = read(args.pair, 2 * 1024 * 1024)
        pair = json.loads(pair_input)
        identities, limits = paired_releases(base, window, pair)
        reports = {}
        for version, cdc, screen in zip(VERSIONS, (args.control_cdc, args.candidate_cdc),
                                       (args.control_screen, args.candidate_screen), strict=True):
            report = window['replay'](base, read(cdc, base['WIRE_LIMIT']), identities[version], limits)
            if screen is not None:
                screen_input = read(screen, 2 * 1024 * 1024)
                report['screen_report_sha256'] = base['sha256'](screen_input)
                report['application_uptime_overlap'] = window['overlap'](
                    base, pair, json.loads(screen_input), report['coverage'], report['fixed_250ms'] is not None)
            reports[version] = report
    except (OSError, ValueError, KeyError, TypeError, InvalidOperation) as error:
        parser.exit(1, f'{error}\n')
    control, candidate = (reports[version] for version in VERSIONS)
    result = dict(pair_sha256=base['sha256'](pair_input), control=control, candidate=candidate,
                  fixed_250ms_GPU_phase_deltas=completed_gpu_phase_deltas(control, candidate),
                  same_scene_verified=False, recovery_verified=False, physical_screen_fps=None, phone_access=False)
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
