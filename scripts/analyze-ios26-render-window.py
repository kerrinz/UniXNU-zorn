#!/usr/bin/env python3
"""Replay a v389/v390 CDC archive and check its time range against ScreenProbe v3."""
import argparse
from decimal import Decimal, InvalidOperation
import json
from pathlib import Path
import runpy


HERE = Path(__file__).resolve().parent
VERSIONS = (389, 390)
WINDOW = 250_000
SHARED_REVIEW = ('root_layout', 'root_image', 'native', 'reviewed_MENU', 'evidence_window', 'trial_limits')
SHARED_INPUT = ('FD', 'manager', 'loader', 'ADT', 'retained_package', 'storage_descriptor', 'cadence_recipe')


def select_releases(legacy, pair):
    require = legacy['require']
    pinned = legacy['pinned_json']
    require((pair['control_version'], pair['candidate_version']) == VERSIONS,
            'Expected the v389 control and v390 allocation candidate')
    reviews = [pinned(pair['release_artifact_reviews'][f'v{version}']) for version in VERSIONS]
    before, after = reviews
    old, new = (pinned(review['inputs']['candidate_record']) for review in reviews)
    old_menu = before['reviewed_MENU']['sha256']
    require(new['baseline']['sha256'] == before['inputs']['candidate_record']['sha256']
            and before['inputs']['boot']['sha256'] != after['inputs']['boot']['sha256']
            and all(before[k] == after[k] for k in SHARED_REVIEW)
            and all(before['inputs'][k]['sha256'] == after['inputs'][k]['sha256'] for k in SHARED_INPUT)
            and old['mode_default_hz'] == new['mode_default_hz'] == 120
            and pair['comparison']['menu_sha256'] == old_menu
            and pair['comparison']['software_refresh_hz'] == 120,
            'v389 and v390 must share the same reviewed 120 Hz display inputs')
    limits = after['evidence_window']
    require(limits['live_scanout_us'] == 500_000 and limits['attempts_limit'] == 32
            and limits['fixed_comparison_us'] == WINDOW, 'Unexpected DSI observation bounds')
    return {version: legacy['capture_identity'](pair, version) for version in VERSIONS}, limits


def scanout_interval(summary, attempts_limit):
    if summary is None or summary['result'] != 'restored' or not summary['start_us']:
        return None
    begin, end = summary['start_us'], summary['stop_us']
    exhausted = summary['cap_reached'] or summary['attempts'] == attempts_limit
    if exhausted:
        # The wire lacks the last attempted timestamp. The last confirmed
        # swap gives a conservative end, even if nobody retried after the cap.
        end = min(end, summary['frames'][-1]['completed_us'] if summary['frames'] else begin)
    return dict(begin_uptime_us=begin, end_uptime_us=end, reached_attempt_limit=exhausted,
                observed_interval_us=end - begin)


def media_time_us(value):
    microseconds = Decimal(value) * 1_000_000
    if not microseconds.is_finite() or microseconds < 0 or microseconds != microseconds.to_integral_value():
        raise ValueError('Expected a nonnegative application uptime in whole microseconds')
    return int(microseconds)


def overlap(legacy, pair, app, coverage, fixed_window_available):
    require = legacy['require']
    probe = legacy['pinned_json'](pair['common_metal_scene'])
    window = app['application_window']
    tag = app['application_run_tag']
    require(app['role'] == 'K80_arm64e' and window['build_id'] == probe['build_id'],
            'Expected the paired K80 ScreenProbe v3 build')
    app_begin = media_time_us(window['measured_begin_uptime_s'])
    app_end = media_time_us(window['measured_end_uptime_s'])
    require(abs(app_end - app_begin - 10_000_000) <= 2, 'Expected a ten-second application interval')
    active_end = min(app_end, media_time_us(window['stopped_uptime_s']))
    tagged = app['matching_optical_run_tag'] is True and set(app['optical_video']['run_tags']) == {tag}
    result = dict(probe_build_id=probe['build_id'], application_run_tag=tag,
                  app_begin_uptime_us=app_begin, app_end_uptime_us=app_end, app_active_end_uptime_us=active_end,
                  app_log_and_clip_linked=tagged,
                  app_capture_complete=tagged and app['complete_app_log_with_matching_optical_brackets'] is True,
                  overlap_us=None,
                  fixed_window_inside_app=None, boot_and_scene_identity_verified=False)
    if coverage is not None:
        begin, end = coverage['begin_uptime_us'], coverage['end_uptime_us']
        result['overlap_us'] = max(0, min(active_end, end) - max(app_begin, begin))
        if fixed_window_available:
            result['fixed_window_inside_app'] = app_begin <= begin and begin + WINDOW <= active_end
    return result


def replay(legacy, raw, identity, limits):
    report = legacy['replay'](raw, identity)
    early = report['early']
    summary = early['early_DSI']
    source = 'early_and_full' if early['full_scanout_cross_checked'] else 'early'
    if summary is None and report['full_scanout_session'] is not None:
        # The legacy caller reports phase totals without absolute bounds
        # when the early text field is absent. Read the full record here.
        clean = legacy['without_early_field'](raw, early['progress_frames'])
        serial, _ = legacy['inspect_progress'](clean, identity['boot_tag'], identity['program_tag'],
                                               identity['wire_schema'], early_touch=True)
        summary = serial['physical313'][0]['panel_timing']['live_scanout']
        source = 'full'
    coverage = scanout_interval(summary, limits['attempts_limit'])
    fixed = report['full_fixed_250ms'] or early['fixed_250ms']
    if coverage is None or coverage['observed_interval_us'] < WINDOW:
        fixed = None
    return dict(identity=identity, CDC=report['CDC'], observation_packets_complete=report['observation_packets_complete'],
                terminal_panic_observed=report['terminal_panic_observed'], timing_source=source if summary else None,
                coverage=coverage, fixed_250ms=fixed,
                fixed_250ms_phases=report['fixed_250ms_phases'] if fixed is not None else None,
                recovery_verified=False, physical_screen_fps=None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--version', type=int, choices=VERSIONS, required=True)
    parser.add_argument('--screen', type=Path, help='saved K80 report from the ScreenProbe v3 video tool')
    parser.add_argument('capture', type=Path)
    args = parser.parse_args()
    legacy = runpy.run_path(str(HERE / 'analyze-ios26-render-capture.py'))
    try:
        read = legacy['read']
        pair = json.loads(read(args.pair, 2 * 1024 * 1024))
        identities, limits = select_releases(legacy, pair)
        raw = read(args.capture, legacy['WIRE_LIMIT'])
        result = replay(legacy, raw, identities[args.version], limits)
        if args.screen is not None:
            screen = json.loads(read(args.screen, 2 * 1024 * 1024))
            result['application_uptime_overlap'] = overlap(
                legacy, pair, screen, result['coverage'], result['fixed_250ms'] is not None)
    except (OSError, ValueError, KeyError, TypeError, InvalidOperation) as exc:
        parser.exit(1, f'{exc}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
