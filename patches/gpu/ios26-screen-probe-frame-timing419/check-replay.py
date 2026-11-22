#!/usr/bin/env python3
"""Replay ScreenProbe v7 against bounded K80 CDC and paired optical fixtures."""

import argparse
import json
from pathlib import Path
import re
import runpy
import subprocess
import sys


REPO = Path(__file__).resolve().parents[3]
SCRIPTS = REPO/'scripts'


def append_timings(raw, start_us, interval_us, missing_presentation=None):
    run = re.search(rb'^ScreenProbe start (build=[0-9a-f]{32} run=[0-9a-f]{8}) ', raw, re.M)[1]
    drain = re.search(rb'^ScreenProbe drain .* submitted=([0-9]+) completed=[0-9]+ presented=([0-9]+) failed=0$', raw, re.M)
    count, presented = map(int, drain.groups())
    assert count == presented
    elapsed = range(start_us, start_us + count * interval_us, interval_us)
    if missing_presentation is not None:
        assert missing_presentation <= count
        raw = raw[:drain.start(2)] + str(count-1).encode() + raw[drain.end(2):]
    frame_rows = []
    for frame, submit in enumerate(elapsed, 1):
        present = 0 if frame == missing_presentation else submit + 500
        frame_rows.append(b'ScreenProbeFrame ' + run + f' id={frame} submit_us={submit} '
                          f'complete_us={submit+100} present_us={present}\n'.encode())
    return raw[:drain.start()] + b''.join(frame_rows) + raw[drain.start():]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('candidate','stage-cdc','pair','optical-fixtures','out'):
        parser.add_argument(f'--{name}',type=Path,required=True)
    args = parser.parse_args()
    args.out.mkdir()
    helper = runpy.run_path(str(SCRIPTS/'check-ios26-screen-probe-cdc.py'))
    pair = json.loads(args.pair.read_bytes())
    build = pair['build_id']
    exact_boot = json.loads((args.candidate/'verified-offline.json').read_bytes())['boot_tag']
    feed = args.stage_cdc.read_bytes()
    previous_boot = re.match(rb'K80 GPU PROGRESS ([0-9a-f]{32}) seq=0,', feed)[1]
    assert previous_boot != exact_boot.encode()
    stage_start = int(re.search(rb',st408=([0-9a-f]+)(?:/[0-9a-f]+){9}\r\n', feed)[1], 16)
    cdc = args.out/'v418-synthetic.raw'
    cdc.write_bytes(feed.replace(b'K80 GPU PROGRESS '+previous_boot, b'K80 GPU PROGRESS '+exact_boot.encode()))
    optical = args.optical_fixtures
    target = stage_start-100_000
    fast = helper['scheduled_log'](build, exact_boot, target, optical/'fast.stderr')
    slow = re.sub(rb'build=[0-9a-f]{32}', b'build='+build.encode(), (optical/'slow.stderr').read_bytes())
    k80, sheng = args.out/'K80.stderr', args.out/'Sheng.stderr'
    k80.write_bytes(append_timings(fast, target+2_000_000, 50_000, missing_presentation=30))
    sheng.write_bytes(append_timings(slow, 52_000_000, 100_000))
    compare = [sys.executable,'-B',str(SCRIPTS/'compare-ios26-screen-fps.py'),'--pair',str(args.pair)]
    for name, log, clip in (('k80',k80,'fast.mkv'), ('sheng',sheng,'slow.mkv')):
        compare += [f'--{name}-log',str(log),f'--{name}-video',str(optical/clip),f'--{name}-rect','0','0','240','240']
    report = args.out/'paired-optical.json'
    report.write_bytes(subprocess.check_output(compare, timeout=45))
    paired = json.loads(report.read_bytes())
    assert paired['comparison']['ordered_advance_difference'] == [80,80]
    assert not paired['comparison']['physical_acceptance_verified']
    k80_timing = paired['K80']['same_frame_optical_and_Metal']
    sheng_timing = paired['Sheng']['same_frame_optical_and_Metal']
    assert k80_timing['observed_frame_ids'] == k80_timing['observed_ids_with_completion_callback'] == 161
    assert k80_timing['observed_ids_with_Metal_presentation_timestamp'] == 160
    assert sheng_timing['observed_ids_with_Metal_presentation_timestamp'] == 81
    for timing in (k80_timing, sheng_timing):
        assert timing['reported_span_comparison'] == dict(optical_first_to_last_ms=8000, metal_reported_first_to_last_ms=8000)
        assert not timing['independently_calibrated']

    replay = [sys.executable,'-B',str(SCRIPTS/'inspect-ios26-screen-probe-cdc.py'),'--pair',str(args.pair),
              '--boot-tag',exact_boot,'--app-log',str(k80)]
    bind = replay + ['--optical-report',str(report),str(cdc)]
    synchronized = json.loads(subprocess.check_output(bind, timeout=20))
    assert synchronized['entire_measurement_in_restored_session']
    assert synchronized['metal_frame_timing'] == paired['K80']['metal_frame_timing']
    assert synchronized['metal_in_app_and_DSI_window'] == dict(begin_us=target+2_000_000,
          end_us=target+12_000_000, completion_callbacks=200, reported_presentations=199)
    assert not synchronized['device_recovery_verified'] and synchronized['physical_screen_fps'] is None

    module = runpy.run_path(str(SCRIPTS/'inspect-ios26-screen-probe-frames.py'))
    original = k80.read_bytes()
    sample = re.search(rb'^ScreenProbeFrame .* id=7 .*\n',original,re.M)[0]

    def refuses(data, error):
        try:
            module['check'](pair,'K80_arm64e',data)
        except ValueError as actual:
            assert error in str(actual), actual
        else:
            raise AssertionError(f'Unexpectedly accepted {error}')

    refuses(original.replace(sample,b''),'count differs')
    refuses(original.replace(sample,sample.replace(b' id=7 ',b' id=6 ')),'committed order')
    bad_identity = re.sub(rb' run=[0-9a-f]{8}', b' run=11111111', sample)
    refuses(original.replace(sample,bad_identity),'different build or run')
    refuses(original.replace(sample,re.sub(rb' complete_us=[0-9]+',b' complete_us=1',sample)), 'valid order or window')
    refuses(original.replace(sample,re.sub(rb' present_us=[0-9]+',b' present_us=0',sample)), 'disagree with drain')
    paired['K80']['metal_frame_timing']['measurements']['metal_completion_callbacks'] = 0
    bad = args.out/'wrong-timing-report.json'
    bad.write_text(json.dumps(paired))
    rejected = subprocess.run(replay+['--optical-report',str(bad),str(cdc)],capture_output=True,text=True,timeout=20)
    assert rejected.returncode and 'frame timing summaries differ' in rejected.stderr
    print('PASS v7 optical IDs, independent Metal timestamps, synchronized DSI window and six negative controls')
    result = dict(passed=True, synthetic=True, exact_kernel_boot_tag=exact_boot, K80=k80_timing, Sheng=sheng_timing,
                  synchronized_K80=synchronized, optical_command=compare, sync_command=bind,
                  negative_controls=6, phone_access=False, physical_screen_fps=None)
    (args.out/'result.json').write_text(json.dumps(result,indent=2)+'\n')


if __name__ == '__main__':
    main()
