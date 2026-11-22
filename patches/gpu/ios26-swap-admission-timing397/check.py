#!/usr/bin/env python3
"""Exercise queue timing serialization and exact preservation of the legacy capture."""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import runpy
import struct
import subprocess
import sys


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
SCRIPTS = REPO/'scripts'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    args = parser.parse_args()
    build = args.build.resolve()
    root = build/'source'
    out = build/'host-tests/swap-admission'
    out.mkdir(parents=True)
    sys.path.insert(0, str(SCRIPTS))
    tool = runpy.run_path(str(SCRIPTS/'inspect-ios26-admission-timing.py'))
    archive = runpy.run_path(str(SCRIPTS/'check-ios26-render-window.py'))
    base = runpy.run_path(str(SCRIPTS/'analyze-ios26-render-capture.py'))
    overlay = runpy.run_path(str(SCRIPTS/'check-ios26-render-capture.py'))['overlay']
    history = json.loads(archive['V366'].read_bytes())
    serial = history['capture']['serial']
    raw = base['read'](serial['path'], base['WIRE_LIMIT'])
    assert base['sha256'](raw) == serial['sha256']
    old_analysis = base['pinned_json'](history['capture']['analysis'])
    live = old_analysis['live_scanout']
    tag = json.loads((build/'verified-offline.json').read_text())['boot_tag']
    prefix, binary = archive['full_capture'](raw, history['boot_tag'], tag, live, overlay)
    requested = [frame['queued_us'] for frame in live['frames']]
    (out/'samples.inc').write_text(f'static constexpr unsigned Start = {live["start_us"]};\n'
        f'static constexpr unsigned Count = {len(requested)};\n'
        f'static constexpr unsigned Requests[Count] = {{{", ".join(map(str, requested))}}};\n')
    ufs = root/'ZornUfsOwner26.cpp'
    source = ufs.read_text()
    start = source.index('static void zorn26_base64_encode(')
    (out/'encoder.inc').write_text(source[start:source.index('#include "ZornJournalWire248.h"', start)])
    fb = root/'MiniIOMobileFramebuffer.cpp'
    native = fb.read_text()
    admission = native.index('fZornAdmitted397[slot] = ZornQueueAdmission397::stamp(')
    assert admission < native.index('fSwapsWaiting++;', admission)
    assert 'show(swap, surfaces, &phase349, gpuReadLease, &deferred, admitted397)' in native
    assert 'if (wrotePixels && !__atomic_load_n(&zornQueueAdmissionPublished397' in native
    binary_path = out/'encode'
    fixture = HERE/'check.cpp'
    command = ['xcrun','clang++','-std=c++17','-g','-O1','-fsanitize=address,undefined',
               '-fno-sanitize-recover=all','-I',str(root),'-I',str(out),str(fixture),'-o',str(binary_path)]
    subprocess.run(command, check=True, timeout=30)
    suffix = subprocess.check_output([str(binary_path)], timeout=15).strip()
    field = tool['FIELD']
    assert suffix.startswith(field)
    pieces = prefix.split(b'\r\n')

    def decorate(extra):
        return b'\r\n'.join(line + extra if tool['DSI_FIELD'] in line
                            and len(line) + len(extra) + 2 < tool['LINE_LIMIT'] else line for line in pieces)

    def reject(data, reason):
        try:
            tool['inspect'](data, tag, 1, full=full)
        except ValueError as error:
            assert reason in str(error), error
        else:
            raise AssertionError('Invalid admission sample was accepted')

    full = dict(old_analysis, boot_tag=tag)
    payload = decorate(suffix) + binary
    path = out/'synthetic-v397.raw'
    path.write_bytes(payload)
    analysis = out/'synthetic-v397-full.json'
    analysis.write_text(json.dumps(full)+'\n')
    legacy = out/'normalized.raw'
    raw_report = subprocess.check_output([sys.executable,'-B',str(SCRIPTS/'inspect-ios26-admission-timing.py'),
        str(path),'--boot-tag',tag,'--te','1','--full-analysis',str(analysis),'--legacy-cdc',str(legacy)],
        text=True, timeout=15)
    report = json.loads(raw_report)
    assert report['missing_stamps'] == 1 and report['physical_screen_fps'] is None
    assert report['full_scanout_cross_checked'] and report['records'][3]['used_DSI_successor_slot']
    assert report['records'][3]['request_to_admitted_us'] == 50
    assert report['records'][3]['swap'] == live['frames'][3]['swap']
    assert legacy.read_bytes() == prefix + binary
    exact_parent = base['pinned_json'](history['exact_package'])
    legacy_identity = dict(boot_tag=tag, live_te=1, wire_schema=370,
        program_tag=exact_parent['artifact_identity']['application_probe_run_id'])
    assert base['replay'](legacy.read_bytes(), legacy_identity)['observation_packets_complete']
    assert tool['inspect'](prefix + binary, tag, 1)['records'] is None
    reject(decorate(suffix + field), 'one admission field')
    token = bytearray(base64.b64decode(suffix[len(field):]))
    struct.pack_into('<I', token, 0, live['start_us'] + 1)
    reject(decorate(field + base64.b64encode(token)), 'window differs')
    struct.pack_into('<I', token, 0, live['start_us'])
    struct.pack_into('<I', token, 20, requested[1] - 1)
    reject(decorate(field + base64.b64encode(token)), 'timestamps differ')
    (out/'result.json').write_text(json.dumps(dict(passed=True, phone_access=False, synthetic=True,
        original_archive=serial, command=command, measured_reports=report, legacy_stream_restored=True,
        fixture_sha256=hashlib.sha256(fixture.read_bytes()).hexdigest()),indent=2)+'\n')
    print('PASS v397 actual encoder, strict timing validation and legacy CDC preservation')


if __name__ == '__main__':
    main()
