#!/usr/bin/env python3
"""Exercise reviewed CDC replay with synthetic overlays on archived v366 timing."""

import argparse
import base64
import json
from pathlib import Path
import re
import runpy
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import zlib

from inspect_ios26_ft313 import COST_END, LAYOUTS, LIVE_FIELDS, LIVE_TRACE_OFFSET
from inspect_ios26_scroll309 import HEADER_BYTES, MENU_MAGIC


HERE = Path(__file__).resolve().parent
EVIDENCE = HERE.parent / 'docs/evidence'
V366 = 'k80-gpu-v366-early-scanout-cdc-device-2026-11-19.json'
V370 = 'k80-ft3683-v370-ufs-lock-incomplete-device-2026-11-19.json'
PREFLIGHT = 'k80-render-preflight-review-2026-11-20.json'
PARTIAL_PAIR = 'k80-render-v384-v385-comparison-2026-11-20.json'
SOFTWARE_REFRESH_PAIR = 'k80-render-v385-v386-comparison-2026-11-20.json'
WRITER_PAIR = 'k80-render-v386-v387-comparison-2026-11-20.json'


def reject(call, expected):
    try:
        call()
    except ValueError as error:
        assert expected in str(error), str(error)
    else:
        raise AssertionError(f'Expected refusal: {expected}')


def overlay(raw, live, te, *, changed_mask=None):
    frames = live['frames']
    if changed_mask is None:
        changed_mask = sum(int(frame['sampled_RGB_changed']) << index for index, frame in enumerate(frames))
    idle = live['writer_gate']['prior_DSI_idle_wait']
    keys = ('status', 'retain', 'start_us', 'stop_us', 'attempts', 'completed', 'refused', 'cap_reached')
    timing = [te, *(live[key] for key in keys), changed_mask, live['entry_phase'], live['restore_phase'],
              live['final_config'], idle['attempts'], idle['reached_idle'], idle['max_elapsed_us'],
              *(frame['completed_us'] - live['start_us'] for frame in frames)]
    tag = b',ds381=' + base64.b64encode(struct.pack(f'<{len(timing)}I', *timing))
    new, count = re.subn(rb',ds366=[0-9a-f/]+', lambda _: tag, raw)
    assert count
    return new


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    tool = runpy.run_path(str(HERE / 'analyze-ios26-render-capture.py'))
    pinned_json, replay, identify = (tool[key] for key in ('pinned_json', 'replay', 'capture_identity'))
    preflight = json.loads((EVIDENCE / PREFLIGHT).read_bytes())
    releases = {version: identify(preflight, version) for version in (383, 384)}
    partial_pair = json.loads((EVIDENCE / PARTIAL_PAIR).read_bytes())
    assert identify(partial_pair, 384) == releases[384]
    releases[385] = identify(partial_pair, 385)
    refresh_pair = json.loads((EVIDENCE / SOFTWARE_REFRESH_PAIR).read_bytes())
    assert identify(refresh_pair, 385) == releases[385]
    releases[386] = identify(refresh_pair, 386)
    refresh_pair['comparison']['software_defaults_hz']['v386'] = 60
    reject(lambda: identify(refresh_pair, 386), 'nominal software refresh')
    writer_pair = json.loads((EVIDENCE / WRITER_PAIR).read_bytes())
    assert identify(writer_pair, 386) == releases[386]
    releases[387] = identify(writer_pair, 387)
    writer_pair['comparison']['software_defaults_hz']['v387'] = 60
    reject(lambda: identify(writer_pair, 387), 'nominal software refresh')
    writer_pair['comparison']['software_defaults_hz']['v387'] = 120
    writer_pair['comparison']['boot_tag_v386'] = releases[385]['boot_tag']
    reject(lambda: identify(writer_pair, 387), 'same 120 Hz presentation inputs')
    writer_pair['comparison']['boot_tag_v386'] = releases[386]['boot_tag']
    writer_pair['release_artifact_reviews']['v386'] = partial_pair['release_artifact_reviews']['v385']
    reject(lambda: identify(writer_pair, 387), 'same 120 Hz presentation inputs')
    historical = json.loads((EVIDENCE / V366).read_bytes())
    capture = historical['capture']
    raw = Path(capture['serial']['path']).read_bytes()
    assert tool['sha256'](raw) == capture['serial']['sha256'] and len(raw) == capture['serial']['bytes']
    live = pinned_json(capture['analysis'])['live_scanout']
    parent = pinned_json(historical['exact_package'])
    identity = dict(boot_tag=historical['boot_tag'], live_te=2, wire_schema=370,
                    program_tag=parent['artifact_identity']['application_probe_run_id'])

    old_magic, size = LAYOUTS[362]
    new_magic, new_size = LAYOUTS[370]
    assert size == new_size
    at = raw.index(old_magic)
    packet = bytearray(raw[at:at + size])
    packet[:8] = new_magic
    # Schema 370 gives its first panel sample to the touch round-trip record.
    # Use an unpublished round trip, leaving the historical DSI trace intact.
    packet[COST_END - 8:COST_END - 8 + 60] = bytes(60)
    struct.pack_into('<2I', packet, size - 8, zlib.crc32(packet[:-8]), 370)
    converted = raw[:at] + packet + raw[at + size:]
    combined = overlay(converted, live, 2)
    at = combined.index(new_magic)
    result = replay(combined, identity)
    window = result['full_fixed_250ms']
    assert result['early']['full_scanout_cross_checked'] and result['early']['fixed_250ms'] == window
    assert window['confirmed_DSI_swaps'] == 7 and window['swaps_with_changed_RGB_samples'] == 6
    gpu = result['fixed_250ms_phases']['GPU_completed']
    assert gpu['completed'] == 7 and gpu['producer_and_issuer_wait']['p50_us'] == 11840
    assert gpu['program_to_DSI']['p50_us'] == 12580 and gpu['CPU_copy']['p50_us'] == 9728
    cache_times = [phase['durations_us']['surface_cache_acquire_us']
                   for frame, phase in zip(live['frames'], (phase for phase in live['attempt_phases']
                                                           if phase['completed']), strict=True)
                   if phase['gpu'] and frame['completed_us'] <= live['start_us'] + tool['WINDOW_US']]
    assert gpu['surface_cache_acquire']['samples'] == len(cache_times) == 7
    assert gpu['surface_cache_acquire']['max_us'] == max(cache_times)
    assert result['full_scanout_session']['seeded_layer_copies'] == 0
    assert result['physical_screen_fps'] is None and not result['recovery_verified']

    seeded = bytearray(packet)
    seed_offset = LIVE_TRACE_OFFSET + 4 * LIVE_FIELDS.index('seeded_copies')
    struct.pack_into('<I', seeded, seed_offset, 3)
    struct.pack_into('<I', seeded, size - 8, zlib.crc32(seeded[:-8]))
    changed = replay(combined[:at] + seeded + combined[at + size:], identity)
    assert changed['full_scanout_session']['seeded_layer_copies'] == 3
    assert changed['fixed_250ms_phases'] == result['fixed_250ms_phases']
    late = replay(re.sub(rb',ds366=[0-9a-f/]+', b'', converted), identity)
    assert late['early']['early_DSI'] is None and late['full_fixed_250ms'] == window
    for partial in (combined[:at], combined[:at + 15]):
        early = replay(partial, identity)
        assert early['early']['fixed_250ms'] == window and early['fixed_250ms_phases'] is None
        assert early['full_scanout_session'] is None

    damaged = bytearray(combined)
    damaged[at + 24] ^= 1
    reject(lambda: replay(bytes(damaged), identity), 'schema or CRC differs')
    reject(lambda: replay(overlay(converted, live, 2, changed_mask=0), identity),
           'full scanout record disagree')
    reject(lambda: replay(combined, releases[384]), 'progress identity')

    early_only = overlay(raw[:raw.index(old_magic)], live, 1)
    captures = {}
    for release in releases.values():
        retagged = early_only.replace(historical['boot_tag'].encode(), release['boot_tag'].encode())
        captures[release['version']] = retagged
        assert replay(retagged, release)['early']['fixed_250ms'] == window
    reject(lambda: replay(captures[385], releases[384]), 'progress identity')
    reject(lambda: replay(captures[386], releases[385]), 'progress identity')
    reject(lambda: replay(captures[387], releases[386]), 'progress identity')
    reject(lambda: replay(captures[386], releases[387]), 'progress identity')

    for version in (386, 387):
        release = releases[version]
        boot = bytes.fromhex(release['boot_tag'])
        writer_packet = bytearray(packet)
        writer_packet[8:24] = boot
        struct.pack_into('<I', writer_packet, size - 8, zlib.crc32(writer_packet[:-8]))
        # These archived thumbnails are a separate typed wire record with a
        # header-only CRC and an immutable image body.
        tail = bytearray(raw[raw.index(old_magic) + size:])
        cursor = 0
        while tail[cursor:cursor + 8] == MENU_MAGIC:
            tail[cursor + 8:cursor + 24] = boot
            crc_offset = cursor + HEADER_BYTES - 4
            struct.pack_into('<I', tail, crc_offset, zlib.crc32(tail[cursor:crc_offset]))
            cursor += HEADER_BYTES + struct.unpack_from('<I', tail, cursor + 28)[0]
        assert cursor == len(tail)
        full_capture = captures[version] + writer_packet + tail
        with TemporaryDirectory(prefix='zorn-offline-render-') as workspace:
            fixture = Path(workspace) / 'synthetic-cdc.raw'
            fixture.write_bytes(full_capture)
            cli = [sys.executable, '-B', str(HERE / 'analyze-ios26-render-capture.py'),
                   '--preflight', str(EVIDENCE / WRITER_PAIR), '--version', str(version), str(fixture)]
            replayed = json.loads(subprocess.check_output(cli, timeout=15))
        assert replayed['early']['full_scanout_cross_checked'] and replayed['full_fixed_250ms'] == window
        assert replayed['fixed_250ms_phases']['GPU_completed'] == gpu

    v370 = json.loads((EVIDENCE / V370).read_bytes())
    incomplete = v370['capture']['serial']
    saved = Path(incomplete['path']).read_bytes()
    assert tool['sha256'](saved) == incomplete['sha256'] and len(saved) == incomplete['bytes']
    no_timing = replay(saved, dict(identity, boot_tag=v370['boot_tag']))
    assert no_timing['early']['progress_frames'] == 30 and no_timing['full_fixed_250ms'] is None

    with args.out.open('x') as output:
        json.dump(dict(passed=True, source='Historical v366 timing with synthetic schema and early fields',
                       releases=releases, historical_CDC=historical['capture']['serial'],
                       historical_analysis=historical['capture']['analysis'], v370_incomplete_CDC=incomplete,
                       fixed_250ms=window, GPU_completed=gpu, physical_screen_fps=None,
                       hardware_qualified=False, phone_access=False), output, indent=2)
        output.write('\n')
    print('PASS paired timing, exact release binding, archived v370 prefix, and refusal controls')


if __name__ == '__main__':
    main()
