#!/usr/bin/env python3
"""Check latest CDC replay and application overlap with archived and synthetic records."""
import argparse
import copy
import json
from pathlib import Path
import re
import runpy
import struct
import subprocess
import sys
import zlib

from inspect_ios26_ft313 import COST_END, LAYOUTS
from inspect_ios26_scroll309 import HEADER_BYTES, MENU_MAGIC


HERE = Path(__file__).resolve().parent
EVIDENCE = HERE.parent / 'docs/evidence'
PAIR = EVIDENCE / 'k80-render-v389-v390-comparison-2026-11-20.json'
V366 = EVIDENCE / 'k80-gpu-v366-early-scanout-cdc-device-2026-11-19.json'


def full_capture(raw, historical_tag, new_tag, live, overlay):
    magic, size = LAYOUTS[362]
    start = raw.index(magic)
    packet = bytearray(raw[start:start + size])
    packet[:8] = LAYOUTS[370][0]
    packet[8:24] = bytes.fromhex(new_tag)
    packet[COST_END - 8:COST_END - 8 + 60] = bytes(60)
    struct.pack_into('<2I', packet, size - 8, zlib.crc32(packet[:-8]), 370)
    # Only retag the supported screenshot envelope. Its payload is unchanged.
    tail = bytearray(raw[start + size:])
    cursor = 0
    while tail[cursor:cursor + 8] == MENU_MAGIC:
        tail[cursor + 8:cursor + 24] = bytes.fromhex(new_tag)
        crc_at = cursor + HEADER_BYTES - 4
        struct.pack_into('<I', tail, crc_at, zlib.crc32(tail[cursor:crc_at]))
        cursor += HEADER_BYTES + struct.unpack_from('<I', tail, cursor + 28)[0]
    assert cursor == len(tail)
    progress = overlay(raw[:start], live, 1).replace(historical_tag.encode(), new_tag.encode())
    return progress, packet + tail


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir()
    previous = runpy.run_path(str(HERE / 'check-ios26-render-capture.py'))
    base = runpy.run_path(str(HERE / 'analyze-ios26-render-capture.py'))
    pair = json.loads(PAIR.read_bytes())
    history = json.loads(V366.read_bytes())
    refs = history['capture']
    raw = base['read'](refs['serial']['path'], base['WIRE_LIMIT'])
    assert base['sha256'](raw) == refs['serial']['sha256']
    live = base['pinned_json'](refs['analysis'])['live_scanout']
    probe = base['pinned_json'](pair['common_metal_scene'])
    app = base['pinned_json'](probe['replay']['result'])['matched'][0]
    screen = args.out / 'synthetic-screen.json'
    screen.write_text(json.dumps(app) + '\n')

    def invoke(label, version, capture, report=None, error=None, pair_path=PAIR):
        path = args.out / f'{label}.raw'
        path.write_bytes(capture)
        command = [sys.executable, '-B', str(HERE / 'analyze-ios26-render-window.py'),
                   '--pair', str(pair_path), '--version', str(version), str(path)]
        if report is not None:
            command.extend(('--screen', str(report)))
        result = subprocess.run(command, text=True, capture_output=True, timeout=15)
        if error is not None:
            assert result.returncode and error in result.stderr, result.stderr
            return result.stderr.strip()
        assert result.returncode == 0, result.stderr
        replay = json.loads(result.stdout)
        assert replay['physical_screen_fps'] is None and not replay['recovery_verified']
        return replay

    captures = {version: full_capture(raw, history['boot_tag'], pair['comparison'][f'boot_tag_v{version}'],
                                      live, previous['overlay']) for version in (389, 390)}
    before = invoke('v389-full', 389, b''.join(captures[389]), screen)
    prefix, tail = captures[390]
    after = invoke('v390-full', 390, prefix + tail, screen)
    assert before['timing_source'] == after['timing_source'] == 'early_and_full'
    assert before['fixed_250ms'] == after['fixed_250ms']
    assert after['fixed_250ms']['confirmed_DSI_swaps'] == 7
    assert after['fixed_250ms_phases']['GPU_completed']['CPU_copy']['p50_us'] == 9728
    partial = after['application_uptime_overlap']
    assert partial['overlap_us'] == 60_297 and not partial['fixed_window_inside_app']
    assert partial['app_log_and_clip_linked'] and not partial['boot_and_scene_identity_verified']

    shifted = args.out / 'synthetic-shifted-screen.json'
    app['application_window'].update(measured_begin_uptime_s='103.000000',
                                     measured_end_uptime_s='113.000000', stopped_uptime_s='113.300000')
    shifted.write_text(json.dumps(app) + '\n')
    plain_prefix = re.sub(rb',ds381=[A-Za-z0-9+/=]+', b'', prefix)
    long_only = invoke('v390-binary-only-timing', 390, plain_prefix + tail, shifted)
    assert long_only['timing_source'] == 'full' and long_only['coverage'] == after['coverage']
    assert long_only['application_uptime_overlap']['fixed_window_inside_app']
    assert long_only['application_uptime_overlap']['overlap_us'] == 500_000
    assert not long_only['application_uptime_overlap']['boot_and_scene_identity_verified']

    shortened = copy.deepcopy(live)
    shortened['frames'] = [row for row in live['frames'] if row['completed_us'] < live['start_us'] + 250_000]
    shortened['attempts'] = 32
    shortened['completed'] = len(shortened['frames'])
    shortened['refused'] = 32 - shortened['completed']
    assert not shortened['cap_reached']
    capped, _ = full_capture(raw, history['boot_tag'], pair['comparison']['boot_tag_v390'],
                             shortened, previous['overlay'])
    exhausted = invoke('v390-unflagged-cap', 390, capped, shifted)
    assert exhausted['coverage']['reached_attempt_limit'] and exhausted['coverage']['observed_interval_us'] < 250_000
    assert exhausted['fixed_250ms'] is None and exhausted['fixed_250ms_phases'] is None

    separated = args.out / 'synthetic-separate-screen.json'
    app['application_window'].update(measured_begin_uptime_s='200.000000',
                                     measured_end_uptime_s='210.000000', stopped_uptime_s='210.300000')
    separated.write_text(json.dumps(app) + '\n')
    early = invoke('v390-early-only', 390, prefix, separated)
    assert early['timing_source'] == 'early' and early['fixed_250ms']['confirmed_DSI_swaps'] == 7
    assert early['fixed_250ms_phases'] is None and early['application_uptime_overlap']['overlap_us'] == 0

    stopped = args.out / 'synthetic-early-stop-screen.json'
    app['application_window'].update(measured_begin_uptime_s='103.000000',
                                     measured_end_uptime_s='113.000000', stopped_uptime_s='112.000000')
    app['complete_app_log_with_matching_optical_brackets'] = False
    stopped.write_text(json.dumps(app) + '\n')
    ended = invoke('v390-app-stopped', 390, prefix + tail, stopped)['application_uptime_overlap']
    assert ended['overlap_us'] == 60_297 and not ended['fixed_window_inside_app']
    assert ended['app_log_and_clip_linked'] and not ended['app_capture_complete']

    altered_pair = args.out / 'mismatched-refresh.json'
    pair['comparison']['software_refresh_hz'] = 60
    altered_pair.write_text(json.dumps(pair) + '\n')
    wrong_mode = invoke('wrong-refresh-control', 390, prefix, pair_path=altered_pair,
                        error='same reviewed 120 Hz display inputs')
    wrong_boot = invoke('wrong-build-wire', 390, b''.join(captures[389]), error='progress identity')
    result = dict(passed=True, archived_historical_timing=refs, newer_wire_and_application_reports_synthetic=True,
                  matched_control=before, matched_candidate=after, early_only=early, long_only=long_only, cap=exhausted,
                  early_application_stop=ended, wrong_refresh_refused=wrong_mode, wrong_boot_refused=wrong_boot,
                  new_hardware_evidence=False, phone_access=False)
    (args.out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print('PASS exact v389/v390 replay, time overlap, unflagged cap, and wrong-boot refusal')


if __name__ == '__main__':
    main()
