#!/usr/bin/env python3
"""Check a saved ScreenProbe v2 application log against archived video markers."""
import argparse
from decimal import Decimal
import hashlib
import json
from pathlib import Path
import re
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
ROLES = ('K80_arm64e', 'reference_arm64')
TIME = r'([0-9]{1,12}\.[0-9]{6})'
BUILD = r'([0-9a-f]{32})'
NUMBER = r'([0-9]{1,8})'
START = re.compile(rf'ScreenProbe start build={BUILD} uptime={TIME} measure_begin={TIME} '
                   rf'measure_end={TIME} marker_deadline={TIME} side=960')
END = re.compile(rf'ScreenProbe end build={BUILD} reason=([a-z_]+) uptime={TIME} '
                 rf'submitted={NUMBER} skipped={NUMBER} marker_attempts={NUMBER} '
                 r'marker_committed=([01]) marker_presented=([01])')
DRAIN = re.compile(rf'ScreenProbe drain build={BUILD} submitted={NUMBER} completed={NUMBER} '
                   rf'presented={NUMBER} failed={NUMBER}')
REASONS = {'end_presented', 'end_marker_unavailable', 'end_marker_not_presented',
           'command_error', 'frame_id_bound', 'inactive'}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read(path, limit):
    require(path.is_file() and not path.is_symlink(), f'Expected a regular archive file: {path}')
    with path.open('rb') as stream:
        data = stream.read(limit + 1)
    require(len(data) <= limit, f'Archive exceeds its bound: {path}')
    return data


def load_build(pair, role):
    ref = pair['builds'][role]
    data = read(Path(ref['path']), 64 * 1024)
    require(len(data) == ref['bytes'] and hashlib.sha256(data).hexdigest() == ref['sha256'],
            'Application build receipt digest differs')
    receipt = json.loads(data)
    architecture = 'arm64e' if role == ROLES[0] else 'arm64'
    identity = receipt['build_id']
    require(receipt['target'] == f'{architecture}-apple-ios26.0'
            and re.fullmatch(BUILD, identity) and identity == pair['build_id'],
            'Application architecture or build ID differs')
    return identity


def app_window(raw, build_id):
    rows = [row for row in raw.decode('utf-8').splitlines() if row.startswith('ScreenProbe ')]
    require(len(rows) == 3, 'Expected a single complete ScreenProbe start, end and drain sequence')
    start, end, drain = (pattern.fullmatch(row) for pattern, row in zip((START, END, DRAIN), rows, strict=True))
    require(start and end and drain, 'Malformed ScreenProbe start, end or drain record')
    require(start[1] == end[1] == drain[1] == build_id, 'ScreenProbe log build ID differs')

    uptime, first, deadline, marker_deadline = (Decimal(start[i]) for i in range(2, 6))
    stop = Decimal(end[3])
    require(all(abs(value - uptime - expected) <= Decimal('0.000001')
                for value, expected in ((first, 2), (deadline, 12), (marker_deadline, 14)))
            and stop >= uptime, 'ScreenProbe measurement interval differs')
    reason = end[2]
    submitted, skipped, attempts, committed, marker = map(int, end.groups()[3:])
    drain_submitted, completed, presented, failed = map(int, drain.groups()[1:])
    require(reason in REASONS and submitted == drain_submitted <= 4094
            and completed <= submitted and presented <= submitted and (not committed or attempts > 0)
            and (not marker or committed), 'ScreenProbe counters or termination reason differ')
    if reason == 'end_presented':
        require(marker and stop >= deadline, 'ScreenProbe end receipt lacks its marker')
    elif reason == 'end_marker_unavailable':
        require(not committed and stop + Decimal('0.000001') >= marker_deadline,
                'ScreenProbe unavailable marker was reported before its deadline')
    elif reason == 'end_marker_not_presented':
        require(committed and not marker and stop + Decimal('0.000001') >= marker_deadline,
                'ScreenProbe marker wait was reported before its deadline')
    return dict(build_id=build_id, start_uptime_s=str(uptime), measured_begin_uptime_s=str(first),
                measured_end_uptime_s=str(deadline), marker_deadline_uptime_s=str(marker_deadline),
                stopped_uptime_s=str(stop), reason=reason, submitted=submitted, skipped=skipped,
                completed=completed, presented=presented, failed=failed, marker_attempts=attempts,
                marker_committed=bool(committed), marker_presented_in_time=bool(marker),
                completed_measurement_and_marker=bool(reason == 'end_presented' and submitted
                                                      and completed == submitted and not failed))


def optical_consistency(window, video):
    return bool(video['warmup_before_measured'] and video['end_after_measured']
                and video['first_frame_id'] is not None
                and 1 <= video['first_frame_id'] <= video['last_frame_id'] <= window['submitted']
                and not video['counts']['order_violations'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--role', choices=ROLES, required=True)
    parser.add_argument('--log', type=Path, required=True, help='saved application stderr')
    parser.add_argument('--rect', type=int, nargs=4, metavar=('X', 'Y', 'WIDTH', 'HEIGHT'), required=True)
    parser.add_argument('video', type=Path)
    args = parser.parse_args()
    try:
        pair = json.loads(read(args.pair, 64 * 1024))
        identity = load_build(pair, args.role)
        raw = read(args.log, 2 * 1024 * 1024)
        window = app_window(raw, identity)
        decode = runpy.run_path(str(HERE / 'inspect-ios26-screen-probe.py'))['inspect']
        video = decode(args.video, args.rect)
        matches = optical_consistency(window, video)
        result = dict(role=args.role, application_log_sha256=hashlib.sha256(raw).hexdigest(),
                      application_window=window, optical_video=video, optical_markers_consistent=matches,
                      complete_app_log_with_optical_brackets=matches and window['completed_measurement_and_marker'],
                      recorded_run_identity_independently_verified=False, physical_complete_panel_fps=None,
                      phone_access=False)
    except (OSError, TypeError, ValueError, KeyError, subprocess.SubprocessError) as exc:
        parser.exit(1, f'{exc}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
