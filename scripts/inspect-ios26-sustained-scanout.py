#!/usr/bin/env python3
"""Replay the sustained K80 scanout summary and its bounded CDC prefix."""

import argparse
from decimal import Decimal, InvalidOperation
import hashlib
import json
from pathlib import Path
import re
import runpy

from inspect_ios26_early_dsi381 import FIELD as EARLY_FIELD
from inspect_ios26_early_dsi381 import LINE_START, inspect as early_inspect


HERE = Path(__file__).resolve().parent
FIELD = b',ls400='
RESULT = {9: 'transfer_uncertain', 10: 'restore_uncertain', 11: 'restored'}
WINDOW_US = 12_000_000
ATTEMPTS = 1536


def decode(field):
    if not re.fullmatch(rb'[0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){9}', field):
        raise ValueError('Sustained scanout summary syntax differs')
    start, stop, first, last, attempts, completed, refused, transfer, status, retain = (
        int(word, 16) for word in field.split(b'/'))
    if (status not in RESULT or retain != (status != 11) or not 0 < start <= stop < 300_000_000
            or not 0 <= completed <= attempts <= ATTEMPTS or not 0 <= refused <= attempts
            or attempts - completed - refused not in ((0, 1) if status == 9 else (0,))
            or not 0 <= transfer <= 13 or (not attempts and transfer)
            or (completed and not start < first <= last <= stop)
            or (completed == 1 and first != last) or (completed > 1 and first == last)
            or (not completed and (first or last))
            or (status == 11 and attempts < ATTEMPTS and stop-start < WINDOW_US-2)):
        raise ValueError('Sustained scanout counters, result, or time window differ')
    return dict(start_us=start, stop_us=stop, nominal_duration_us=WINDOW_US,
                first_DSI_completion_us=first or None, last_DSI_completion_us=last or None,
                attempts=attempts, completed=completed, refused=refused, last_transfer=transfer,
                result=RESULT[status], retain=bool(retain), attempt_limit_reached=attempts == ATTEMPTS,
                DSI_completions_per_active_second=(completed * 1_000_000 / (stop-start)
                                                    if status == 11 and stop > start else None))


def inspect(raw, tag, expected_te=1):
    # The early reader checks the boot ID, sequence, line bound and ds381.
    # An ls400 suffix may appear with or without ds381/qa397.
    early = early_inspect(raw, tag, expected_te)
    parts = raw.split(b'\r\n', early['progress_frames'])
    copies, token = 0, None
    for index in range(early['progress_frames']):
        head, marker, tail = parts[index].partition(FIELD)
        if not marker:
            continue
        if index < 3 or token is not None and tail != token:
            raise ValueError('Sustained scanout publication differs between progress lines')
        copies += 1
        token = tail
        parts[index] = head
    if not early['progress_frames'] and raw.startswith(LINE_START):
        raise ValueError('No complete progress line for this boot')
    summary = decode(token) if token is not None else None
    prefix = early['early_DSI']
    if summary is not None and prefix is not None:
        if (prefix['result'] != summary['result'] or prefix['retain'] != summary['retain']
                or prefix['start_us'] != summary['start_us']
                or any(prefix[k] > summary[k] for k in ('attempts', 'completed', 'refused'))
                or (prefix['frames'] and (
                    prefix['frames'][0]['completed_us'] != summary['first_DSI_completion_us']
                    or prefix['frames'][-1]['completed_us'] > summary['last_DSI_completion_us']))):
            raise ValueError('Sustained scanout summary and short DSI prefix differ')
    clean = b'\r\n'.join(parts)
    admission = runpy.run_path(str(HERE/'inspect-ios26-admission-timing.py'))['inspect'](clean, tag, expected_te)
    return dict(boot_tag=tag, sustained_summary=summary, summary_copies=copies,
                early_DSI_prefix=prefix, queue_admission_prefix=admission,
                raw_sha256=hashlib.sha256(raw).hexdigest(), physical_screen_fps=None,
                OS_recovery_verified=False, phone_access=False), clean


def application_overlap(summary, screen):
    window = screen['application_window']
    if screen['role'] != 'K80_arm64e' or not screen['complete_app_log_with_matching_optical_brackets']:
        raise ValueError('Expected the K80 ScreenProbe report with matching optical markers')
    timestamps = [Decimal(window[key]) * 1_000_000 for key in
                  ('measured_begin_uptime_s', 'measured_end_uptime_s', 'stopped_uptime_s')]
    if any(not value.is_finite() or value < 0 or value != value.to_integral_value() for value in timestamps):
        raise ValueError('Invalid ScreenProbe uptime')
    begin, end, stop = map(int, timestamps)
    if abs(end - begin - 10_000_000) > 2 or stop < end:
        raise ValueError('Unexpected ScreenProbe measurement duration or end')
    return dict(application_run_tag=screen['application_run_tag'],
                overlap_us=max(0, min(end, summary['stop_us']) - max(begin, summary['start_us'])),
                entire_app_window_inside_restored_session=(summary['result'] == 'restored'
                    and summary['start_us'] <= begin and end <= summary['stop_us']),
                same_boot_and_scene_verified=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--boot-tag', required=True)
    parser.add_argument('--cadence', type=int, choices=(1, 2), default=1)
    parser.add_argument('--screen', type=Path, help='paired K80 v3 ScreenProbe replay JSON')
    parser.add_argument('--legacy-cdc', type=Path, help='write a separate stream with the sustained suffix removed')
    args = parser.parse_args()
    from inspect_ios26_gpu_progress236 import WIRE_LIMIT
    try:
        with args.capture.open('rb') as f:
            raw = f.read(WIRE_LIMIT + 1)
        if len(raw) > WIRE_LIMIT:
            raise ValueError('CDC data exceeds the archive bound')
        report, clean = inspect(raw, args.boot_tag, args.cadence)
        if args.screen:
            report['application_uptime_overlap'] = None
            with args.screen.open('rb') as f:
                data = f.read(2 * 1024**2 + 1)
            if len(data) > 2 * 1024**2:
                raise ValueError('ScreenProbe JSON exceeds the archive bound')
            screen = json.loads(data)
            if report['sustained_summary'] is not None:
                report['application_uptime_overlap'] = application_overlap(report['sustained_summary'], screen)
        if args.legacy_cdc:
            with args.legacy_cdc.open('xb') as out:
                out.write(clean)
    except (ValueError, OSError, TypeError, KeyError, InvalidOperation) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
