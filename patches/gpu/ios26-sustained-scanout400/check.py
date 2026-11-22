#!/usr/bin/env python3
"""Check the native sustained scanout, bounded CDC field, and saved replay."""

import argparse
from decimal import Decimal
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import sys


HERE = Path(__file__).resolve().parent
SCRIPTS = HERE.parents[2]/'scripts'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('--out', type=Path)
    args = parser.parse_args()
    build = args.build.resolve()
    src = build/'source'
    out = args.out.resolve() if args.out else build/'host-tests/sustained-final'
    out.mkdir(parents=True)
    board, ufs = (src/n for n in ('ZornUiSceneService269.cpp', 'ZornUfsOwner26.cpp'))
    start, end = '        [](Live::Session &s, uint32_t swap', '        [](Live::Session &s, uint8_t *original)'
    text = board.read_text()
    (out/'transfer.inc').write_text(text[text.index(start):text.index(end)].rstrip().removesuffix(',')+'\n')
    text = ufs.read_text()
    start, end = '    ZornSustainedScanout400::Summary sustained{};', '    if(size){p->emittedPoint'
    (out/'append.inc').write_text(text[text.index(start):text.index(end, text.index(start))])
    text = (src/'ZornGen7DarwinBoardOwner.cpp').read_text()
    start = text.index('static bool zorn26_legacy_trace_complete400()')
    end = text.index('extern "C" void zorn26_scanout_reservation_snapshot345', start)
    (out/'legacy.inc').write_text(text[start:end])
    command = ['xcrun','clang++','-std=c++17','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all',
               '-I',str(src),'-I',str(out),str(HERE/'check.cpp'),'-o',str(out/'check')]
    subprocess.run(command, check=True, timeout=30)
    native = subprocess.check_output([str(out/'check')], text=True, timeout=15).strip()

    sys.path.insert(0, str(SCRIPTS))
    tools = runpy.run_path(str(SCRIPTS/'inspect-ios26-sustained-scanout.py'))
    tag = json.loads((build/'verified-offline.json').read_bytes())['boot_tag']
    fixture = build/'host-tests/swap-admission/synthetic-v397.raw'
    legacy = fixture.read_bytes()
    original, cleaned = tools['inspect'](legacy, tag)
    assert cleaned == legacy and original['sustained_summary'] is None
    prefix = original['early_DSI_prefix']
    assert prefix and prefix['completed'] > 0
    begin = prefix['start_us']
    first = prefix['frames'][0]['completed_us']

    def wire(row):
        return tools['FIELD'] + b'/'.join(f'{v:x}'.encode('ascii') for v in row)

    progress_lines = original['queue_admission_prefix']['progress_frames']
    pieces = legacy.split(b'\r\n', progress_lines)
    where = [i for i,line in enumerate(pieces[:-1]) if b',ds381=' in line]
    assert len(where) >= 2
    good_wire = wire([begin,begin+12_000_000,first,begin+11_997_000,1450,1400,50,12,11,0])

    def decorate(value):
        assert all(len(pieces[i])+len(value)+2 <= 3072 for i in where)
        return b'\r\n'.join(line + value if i in where else line for i,line in enumerate(pieces))

    capture = out/'synthetic-sustained.raw'
    capture.write_bytes(decorate(good_wire))
    retained = out/'legacy.raw'
    times = dict(measured_begin_uptime_s=str(Decimal(begin+1_000_000)/1_000_000),
                 measured_end_uptime_s=str(Decimal(begin+11_000_000)/1_000_000),
                 stopped_uptime_s=str(Decimal(begin+11_030_000)/1_000_000))
    app = dict(role='K80_arm64e', application_window=times, application_run_tag='01234567',
               complete_app_log_with_matching_optical_brackets=True)
    app_out = out/'synthetic-screen.json'
    app_out.write_text(json.dumps(app)+'\n')
    replay = [sys.executable,'-B',str(SCRIPTS/'inspect-ios26-sustained-scanout.py'),
              str(capture),'--boot-tag',tag,'--legacy-cdc',str(retained),'--screen',str(app_out)]
    report = json.loads(subprocess.check_output(replay, text=True, timeout=15))
    assert report['sustained_summary']['completed'] == 1400
    assert report['sustained_summary']['DSI_completions_per_active_second'] == 1400/12
    assert report['early_DSI_prefix'] == original['early_DSI_prefix']
    assert report['queue_admission_prefix'] == original['queue_admission_prefix']
    assert report['application_uptime_overlap']['overlap_us'] == 10_000_000
    assert report['application_uptime_overlap']['entire_app_window_inside_restored_session']
    assert not report['application_uptime_overlap']['same_boot_and_scene_verified']
    assert report['physical_screen_fps'] is None and retained.read_bytes() == legacy

    def reject(raw, text):
        try:
            tools['inspect'](raw, tag)
        except ValueError as error:
            assert text in str(error), error
        else:
            raise AssertionError('Inconsistent sustained archive accepted')

    tail = wire([begin,begin+701_000,first,begin+670_000,66,63,2,10,9,1])
    broken = [pieces[i].split(b',ds381=',1)[0] + tail if i in where else line
              for i,line in enumerate(pieces[:-1])]
    terminal, _ = tools['inspect'](b'\r\n'.join([*broken,pieces[-1]]), tag)
    assert terminal['sustained_summary']['result'] == 'transfer_uncertain'
    assert terminal['sustained_summary']['retain']
    assert terminal['sustained_summary']['DSI_completions_per_active_second'] is None
    assert terminal['early_DSI_prefix'] is None and terminal['queue_admission_prefix']['records'] is None
    reject(decorate(wire([begin+1,begin+12_000_001,first,begin+11_997_000,1450,1400,50,12,11,0])),
           'short DSI prefix differ')
    reject(decorate(wire([begin,begin+12_000_000,first,begin+11_997_000,9000,1400,7600,12,11,0])),
           'counters, result, or time window differ')
    reject(decorate(good_wire).replace(good_wire, good_wire.replace(b'/5aa/',b'/5a9/'),1),
           'publication differs')
    result = dict(passed=True, phone_access=False, DSI_simulated=True, command=command, native=native,
                  original_synthetic_CDC_sha256=hashlib.sha256(legacy).hexdigest(), replay=replay,
                  restored=report, late_terminal=terminal)
    (out/'result.json').write_text(json.dumps(result, indent=2)+'\n')
    print('PASS sustained transfer bounds, CDC capacity, late uncertainty, and ScreenProbe uptime overlap')


if __name__ == '__main__':
    main()
