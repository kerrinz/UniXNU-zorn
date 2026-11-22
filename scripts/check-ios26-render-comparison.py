#!/usr/bin/env python3
"""Exercise the exact comparison CLI with synthetic changes to archived CDC timings."""

import argparse
import json
from pathlib import Path
import runpy
import struct
import subprocess
import sys
import zlib

from inspect_ios26_ft313 import LAYOUTS, LIVE_FRAMES, PHASE_OFFSET


SCRIPTS = Path(__file__).resolve().parent


def halve_cache_samples(tail):
    magic, size = LAYOUTS[370]
    assert tail.startswith(magic)
    packet = bytearray(tail[:size])
    for index in range(LIVE_FRAMES):
        offset = PHASE_OFFSET + index * 16 + 8
        wait_and_cache, copy_and_status = struct.unpack_from('<2I', packet, offset)
        # Keep valid GPU-timed completions; preserve the wait and frame flags.
        complete_gpu_timing = 0x8030
        if ((copy_and_status >> 16) & complete_gpu_timing) != complete_gpu_timing:
            continue
        cache = (wait_and_cache >> 16) // 2
        struct.pack_into('<I', packet, offset, cache << 16 | (wait_and_cache & 0xffff))
    struct.pack_into('<I', packet, size - 8, zlib.crc32(packet[:-8]))
    return packet + tail[size:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir()
    archive = runpy.run_path(str(SCRIPTS / 'check-ios26-render-window.py'))
    overlay = runpy.run_path(str(SCRIPTS / 'check-ios26-render-capture.py'))['overlay']
    base = runpy.run_path(str(SCRIPTS / 'analyze-ios26-render-capture.py'))
    pair = json.loads(args.pair.read_bytes())
    historical = json.loads(archive['V366'].read_bytes())
    serial = historical['capture']['serial']
    raw = base['read'](serial['path'], base['WIRE_LIMIT'])
    assert base['sha256'](raw) == serial['sha256'] and len(raw) == serial['bytes']
    live = base['pinned_json'](historical['capture']['analysis'])['live_scanout']
    captures = [archive['full_capture'](raw, historical['boot_tag'], pair['comparison'][f'boot_tag_v{version}'],
                                        live, overlay) for version in (391, 392)]
    control, candidate, early = (args.out / name for name in ('control.raw', 'candidate.raw', 'early.raw'))
    control.write_bytes(b''.join(captures[0]))
    candidate.write_bytes(captures[1][0] + halve_cache_samples(captures[1][1]))
    early.write_bytes(captures[1][0])
    probe = base['pinned_json'](pair['common_metal_scene'])
    report = base['pinned_json'](probe['replay']['result'])['matched'][0]
    report['application_window'].update(measured_begin_uptime_s='103.000000',
                                        measured_end_uptime_s='113.000000', stopped_uptime_s='113.300000')
    screen = args.out / 'synthetic-v392-screen.json'
    screen.write_text(json.dumps(report) + '\n')

    def invoke(second, *, first=control, comparison=args.pair, error=None):
        call = [sys.executable, '-B', str(SCRIPTS / 'compare-ios26-render-captures.py'),
                '--pair', str(comparison), '--candidate-screen', str(screen), str(first), str(second)]
        process = subprocess.run(call, check=False, capture_output=True, text=True, timeout=15)
        if error is not None:
            assert process.returncode and error in process.stderr, process.stderr
            return process.stderr.strip()
        assert process.returncode == 0, process.stderr
        result = json.loads(process.stdout)
        assert not result['same_scene_verified'] and not result['recovery_verified']
        assert result['physical_screen_fps'] is None and not result['phone_access']
        return result

    result = invoke(candidate)
    samples = [result[label]['fixed_250ms_phases']['GPU_completed']['surface_cache_acquire']
               for label in ('control', 'candidate')]
    assert [(item['samples'], item['p50_us']) for item in samples] == [(7, 320), (7, 128)]
    delta = result['fixed_250ms_GPU_phase_deltas']
    assert delta['surface_cache_acquire']['candidate_minus_control_us']['p50_us'] == -192
    for phase in ('producer_and_issuer_wait', 'CPU_copy', 'program_to_DSI'):
        assert not any(delta[phase]['candidate_minus_control_us'].values())
    assert result['candidate']['application_uptime_overlap']['fixed_window_inside_app']
    assert not result['candidate']['application_uptime_overlap']['boot_and_scene_identity_verified']
    truncated = invoke(early)
    assert truncated['candidate']['fixed_250ms']['confirmed_DSI_swaps'] == 7
    assert truncated['fixed_250ms_GPU_phase_deltas'] is None
    mixed = invoke(control, error='progress identity')

    altered = args.out / 'mismatched-input.json'
    pair['comparison']['software_refresh_hz'] = 60
    altered.write_text(json.dumps(pair) + '\n')
    wrong_refresh = invoke(candidate, comparison=altered, error='matching display inputs')
    pair['comparison']['software_refresh_hz'] = 120
    pair['release_artifact_reviews']['v392'] = pair['release_artifact_reviews']['v391']
    altered.write_text(json.dumps(pair) + '\n')
    wrong_parent = invoke(candidate, comparison=altered, error='exact v391 parent and v392 candidate')
    (args.out / 'result.json').write_text(json.dumps(dict(
        pass_host=True, synthetic=True, v366_serial=serial, complete=result, truncated=truncated,
        mixed_boot_refused=mixed, wrong_refresh_refused=wrong_refresh, wrong_parent_refused=wrong_parent),
        indent=2) + '\n')
    print('PASS exact pair, independent cache timing delta, truncated and wrong-boot captures')


if __name__ == '__main__':
    main()
