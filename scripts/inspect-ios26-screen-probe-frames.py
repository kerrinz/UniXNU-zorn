#!/usr/bin/env python3
"""Validate per-frame Metal timestamps in a bounded ScreenProbe archive."""

import argparse
from decimal import Decimal
import hashlib
import json
from pathlib import Path
import re
import runpy


HERE = Path(__file__).resolve().parent
TAG_TOOLS = HERE.parent/'patches/gpu/ios26-screen-probe-run-tag3/inspect-run.py'
ROLES = ('K80_arm64e', 'reference_arm64')
FRAME = re.compile(rb'ScreenProbeFrame build=([0-9a-f]{32}) run=([0-9a-f]{8}) '
                   rb'id=([1-9][0-9]{0,3}) submit_us=([0-9]{1,16}) '
                   rb'complete_us=([0-9]{1,16}) present_us=([0-9]{1,16})')


def check(pair, role, raw):
    window = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-window.py'))
    tags = runpy.run_path(str(TAG_TOOLS))
    require = window['require']
    require(pair['wire_version'] == 3 and pair.get('frame_timing_version') == 1,
            'Expected a frame-timing ScreenProbe pair')
    build = window['load_build'](pair, role)
    app, run = tags['app_run'](window, raw, build)
    begin = int(Decimal(app['measured_begin_uptime_s']) * 1_000_000)
    end = int(Decimal(app['measured_end_uptime_s']) * 1_000_000)
    rows = [row for row in raw.splitlines() if row.startswith(b'ScreenProbeFrame ')]
    require(len(rows) == app['submitted'], 'Frame timing count differs from committed drawables')
    times, previous = {}, begin - 1
    for expected, row in enumerate(rows, 1):
        match = FRAME.fullmatch(row)
        require(match is not None and match[1].decode() == build and match[2].decode() == run,
                'Frame timing record belongs to a different build or run')
        frame, submitted, completed, presented = map(int, match.groups()[2:])
        require(frame == expected, 'Frame IDs do not appear once each in committed order')
        # Commit arithmetic and log formatting round to microseconds in
        # different directions. Completion and presentation are independent.
        require(submitted > 0 and previous <= submitted and begin - 1 <= submitted <= end + 1
                and (not completed or completed >= submitted)
                and (not presented or presented >= submitted), 'Frame timing is outside its valid order or window')
        times[frame] = (submitted, completed, presented)
        previous = submitted
    completions = [row[1] for row in times.values() if row[1]]
    presentations = [row[2] for row in times.values() if row[2]]
    require(len(completions) == app['completed'] and len(presentations) == app['presented'],
            'Frame timing completion or presentation totals disagree with drain')
    summary = dict(role=role, build_id=build, application_run_tag=run,
                   app_log_sha256=hashlib.sha256(raw).hexdigest(),
                   measurements=dict(submitted=len(times), metal_completion_callbacks=len(completions),
                       metal_reported_presentations=len(presentations),
                       completions_in_app_window=sum(begin <= value < end for value in completions),
                       presentations_in_app_window=sum(begin <= value < end for value in presentations)),
                   physical_screen_fps=None)
    return summary, times


def match_optical(times, measured, begin, end):
    seen = {}
    for stamp, frame in measured:
        if begin <= stamp <= end:
            seen.setdefault(frame, stamp)
    anchors = [(stamp, times[frame][2]) for frame, stamp in seen.items() if times[frame][2]]
    span = None
    if len(anchors) >= 2:
        first, last = anchors[0], anchors[-1]
        span = dict(optical_first_to_last_ms=float((last[0]-first[0])*1000),
                    metal_reported_first_to_last_ms=(last[1]-first[1])/1000)
    return dict(observed_frame_ids=len(seen),
                observed_ids_with_completion_callback=sum(bool(times[frame][1]) for frame in seen),
                observed_ids_with_Metal_presentation_timestamp=len(anchors),
                reported_span_comparison=span, independently_calibrated=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--role', choices=ROLES, required=True)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    try:
        read = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-window.py'))['read']
        summary, _ = check(json.loads(read(args.pair, 64 * 1024)), args.role, read(args.log, 2 * 1024**2))
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(summary, indent=2))


if __name__ == '__main__':
    main()
