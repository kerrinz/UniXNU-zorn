#!/usr/bin/env python3
"""Bind a scheduled ScreenProbe run to the same K80 boot's CDC archive."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy

from inspect_ios26_gpu_progress236 import WIRE_LIMIT


HERE = Path(__file__).resolve().parent


def check(pair, exact_boot, raw_log, raw_cdc, cadence=1):
    synchronize = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-sync.py'))['check_archive']
    result, scanout = synchronize(pair, exact_boot, raw_log, raw_cdc, cadence)
    result.update(stage_summary=scanout['stage_summary'],
                  stage_summary_copies=scanout['stage_summary_copies'])
    if pair.get('frame_timing_version') is not None:
        timing = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-frames.py'))
        summary, times = timing['check'](pair, 'K80_arm64e', raw_log)
        result['metal_frame_timing'] = summary
        session = result['scanout']
        if session is not None:
            begin = max(result['measured_begin_us'], session['start_us'])
            end = max(begin, min(result['measured_end_us'], session['stop_us']))
            result['metal_in_app_and_DSI_window'] = dict(begin_us=begin, end_us=end,
                completion_callbacks=sum(begin <= row[1] < end for row in times.values()),
                reported_presentations=sum(begin <= row[2] < end for row in times.values()))
    return result


def optical_binding(sync, pair_sha256, raw_report):
    report = json.loads(raw_report)
    k80 = report['K80']
    if (report['build_pair_sha256'] != pair_sha256 or k80['role'] != 'K80_arm64e'
            or k80['log_sha256'] != sync['app_log_sha256'] or k80['run_tag'] != sync['application_run_tag']):
        raise ValueError('K80 optical replay is from a different app log or build pair')
    if 'metal_frame_timing' in sync and k80.get('metal_frame_timing') != sync['metal_frame_timing']:
        raise ValueError('K80 optical and CDC frame timing summaries differ')
    video = k80['video_sha256']
    if not re.fullmatch(r'[0-9a-f]{64}', video):
        raise ValueError('K80 optical replay has an invalid video digest')
    return dict(report_sha256=hashlib.sha256(raw_report).hexdigest(), video_sha256=video,
                same_build_pair_and_K80_application_log=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--boot-tag', required=True)
    parser.add_argument('--app-log', type=Path, required=True)
    parser.add_argument('--cadence', type=int, choices=(0, 1, 2), default=1)
    parser.add_argument('--optical-report', type=Path, help='JSON from compare-ios26-screen-fps.py')
    parser.add_argument('cdc', type=Path)
    args = parser.parse_args()
    try:
        read = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-window.py'))['read']
        pair_raw = read(args.pair, 64 * 1024)
        result = check(json.loads(pair_raw), args.boot_tag,
                       read(args.app_log, 2 * 1024**2), read(args.cdc, WIRE_LIMIT), args.cadence)
        if args.optical_report:
            result['optical_binding'] = optical_binding(
                result, hashlib.sha256(pair_raw).hexdigest(), read(args.optical_report, 2 * 1024**2))
    except (ValueError, KeyError, OSError, TypeError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
