#!/usr/bin/env python3
"""Check a ScreenProbe log against the exact v401 boot and DSI archive."""

import argparse
from decimal import Decimal
import hashlib
import json
from pathlib import Path
import re
import runpy


HERE = Path(__file__).resolve().parent
TAG_TOOLS = HERE.parent/'patches/gpu/ios26-screen-probe-run-tag3/inspect-run.py'
SYNC = re.compile(rb'ScreenProbeSync build=([0-9a-f]{32}) run=([0-9a-f]{8}) '
                  rb'boot=([0-9a-f]{32}) target_us=([1-9][0-9]{0,8})')


def check_archive(pair, exact_boot, raw_log, raw_cdc, cadence):
    apps = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-window.py'))
    tag = runpy.run_path(str(TAG_TOOLS))
    apps['require'](pair['K80_sync_version'] == 401 and pair['wire_version'] == 3, 'Expected the scheduled ScreenProbe pair')
    build = apps['load_build'](pair, 'K80_arm64e')
    window, run = tag['app_run'](apps, raw_log, build)
    sync_lines = [line for line in raw_log.splitlines() if line.startswith(b'ScreenProbeSync ')]
    record = SYNC.fullmatch(sync_lines[0]) if len(sync_lines) == 1 else None
    if record is None or (record[1].decode(), record[2].decode(), record[3].decode()) != (build, run, exact_boot):
        raise ValueError('ScreenProbe schedule identity differs from the app or CDC boot')
    requested = int(record[4])
    if (requested >= 300_000_000 or Decimal(window['start_uptime_s']) * 1_000_000 != requested
            or not window['completed_measurement_and_marker']):
        raise ValueError('ScreenProbe did not complete its scheduled measurement window')
    from inspect_ios26_gpu_progress236 import WIRE_LIMIT
    if len(raw_cdc) > WIRE_LIMIT:
        raise ValueError('CDC data exceeds the archive bound')
    progress = raw_cdc.split(b'\r\n', 30)
    thermal = None
    if any(line.startswith(b'K80 GPU PROGRESS ') and b',ep443=' in line for line in progress[:30]):
        decode = runpy.run_path(str(HERE/'inspect-ios26-epss443.py'))['inspect']
        thermal, normalized = decode(raw_cdc, exact_boot)
    else:
        normalized = raw_cdc
    stage = runpy.run_path(str(HERE/'inspect-ios26-stage408.py'))['inspect']
    cdc, _ = stage(normalized, exact_boot, cadence)
    if not cdc['queue_admission_prefix']['progress_frames']:
        raise ValueError('No complete CDC progress record for the scheduled boot')
    summary = cdc['sustained_summary']
    start = int(Decimal(window['measured_begin_uptime_s']) * 1_000_000)
    end = int(Decimal(window['measured_end_uptime_s']) * 1_000_000)
    covered = None
    if summary:
        if summary['start_us'] + 2 < requested:
            raise ValueError('The sustained DSI session preceded the published schedule')
        covered = max(0, min(end, summary['stop_us']) - max(start, summary['start_us']))
    result = dict(boot_tag=exact_boot, build_id=build, application_run_tag=run,
                app_log_sha256=hashlib.sha256(raw_log).hexdigest(), CDC_sha256=hashlib.sha256(raw_cdc).hexdigest(),
                target_us=requested, measured_begin_us=start, measured_end_us=end,
                scanout=summary, matched_boot_tag_from_CDC_and_application=True,
                measured_overlap_us=covered, entire_measurement_in_restored_session=(
                    summary is not None and summary['result'] == 'restored' and covered == end - start),
                device_recovery_verified=False, physical_screen_fps=None, phone_access=False)
    if thermal is not None:
        result['cpu_cap_and_tsens'] = thermal
    return result, cdc


def check(pair, exact_boot, raw_log, raw_cdc, cadence=1):
    result, _ = check_archive(pair, exact_boot, raw_log, raw_cdc, cadence)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--boot-tag', required=True)
    parser.add_argument('--app-log', type=Path, required=True)
    parser.add_argument('--cadence', type=int, choices=(0, 1, 2), default=1)
    parser.add_argument('cdc', type=Path)
    args = parser.parse_args()
    from inspect_ios26_gpu_progress236 import WIRE_LIMIT
    try:
        read = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-window.py'))['read']
        result = check(json.loads(read(args.pair, 64 * 1024)), args.boot_tag,
                       read(args.app_log, 2 * 1024**2), read(args.cdc, WIRE_LIMIT), args.cadence)
    except (ValueError, KeyError, OSError, TypeError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
