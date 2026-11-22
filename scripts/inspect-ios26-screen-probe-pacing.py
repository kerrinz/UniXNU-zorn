#!/usr/bin/env python3
"""Read ScreenProbe callback cadence and submission backpressure from its app log."""

import argparse
from decimal import Decimal
import hashlib
import json
from pathlib import Path
import re
import runpy


HERE = Path(__file__).resolve().parent
TAG_TOOLS = HERE.parent/'patches/gpu/ios26-screen-probe-run-tag3/inspect-run.py'
FIELDS = ('callbacks','busy','no_drawable','encode_failed','deadline','drawable_calls',
          'first_us','last_us','max_gap_us','drawable_total_us','drawable_max_us')
LINE = re.compile(r'ScreenProbePacing build=([0-9a-f]{32}) run=([0-9a-f]{8})'
                  + ''.join(f' {name}=([0-9]{{1,16}})' for name in FIELDS))


def check(pair, role, raw):
    window = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-window.py'))
    tagged = runpy.run_path(str(TAG_TOOLS))
    require = window['require']
    require(pair['wire_version']==3 and pair['pacing_version']==1, 'Expected the pacing-enabled ScreenProbe pair')
    build = window['load_build'](pair, role)
    app, run = tagged['app_run'](window, raw, build)
    rows = [line for line in raw.decode('utf-8').splitlines() if line.startswith('ScreenProbePacing ')]
    record = LINE.fullmatch(rows[0]) if len(rows)==1 else None
    require(record is not None and record[1]==build and record[2]==run, 'Pacing record identity differs')
    summary = dict(zip(FIELDS, map(int, record.groups()[2:]), strict=True))
    callbacks, calls = summary['callbacks'], summary['drawable_calls']
    skips = sum(summary[name] for name in ('busy','no_drawable','encode_failed','deadline'))
    require(callbacks == app['submitted']+app['skipped'] and skips == app['skipped']
            and calls == callbacks-summary['busy'], 'Pacing totals differ from the app submission counts')
    first, last, gap = (summary[name] for name in ('first_us','last_us','max_gap_us'))
    elapsed = last-first
    begin = int(Decimal(app['measured_begin_uptime_s']) * 1_000_000)
    end = int(Decimal(app['measured_end_uptime_s']) * 1_000_000)
    require((callbacks==0 and first==last==gap==0)
            or (callbacks>0 and begin-1<=first<=last<=end+1
                and 0<=gap<=elapsed<=(callbacks-1)*gap),
            'Pacing callback timestamps differ from the measurement window')
    total, largest = summary['drawable_total_us'], summary['drawable_max_us']
    require(0 <= largest <= total <= calls*largest, 'Pacing drawable wait totals differ')
    return dict(role=role, build_id=build, application_run_tag=run, app_log_sha256=hashlib.sha256(raw).hexdigest(),
                application_window=app, pacing=summary,
                callback_rate_over_observed_span=(callbacks-1)*1_000_000/elapsed if elapsed else None,
                drawable_mean_us=total/calls if calls else None, physical_screen_fps=None)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--role', choices=('K80_arm64e','reference_arm64'), required=True)
    parser.add_argument('log', type=Path)
    args = parser.parse_args()
    try:
        read = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-window.py'))['read']
        report = check(json.loads(read(args.pair, 64*1024)), args.role, read(args.log, 2*1024**2))
    except (OSError, ValueError, TypeError, KeyError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(report,indent=2))


if __name__ == '__main__':
    main()
