#!/usr/bin/env python3
"""Exercise scheduled probe, modern CDC, and optical replay using offline fixtures."""

import argparse
from decimal import Decimal
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys


HERE = Path(__file__).resolve().parent


def sec(us):
    return str((Decimal(us)/1_000_000).quantize(Decimal('.000001')))


def scheduled_log(build, boot, target, fixture):
    raw = fixture.read_text()
    original = re.search(r'^ScreenProbe start build=([0-9a-f]{32}) run=([0-9a-f]{8})', raw, re.M)
    assert original
    raw = raw.replace(original[1], build)
    for old, offset in ((50, 0), (52, 2_000_000), (62, 12_000_000), (64, 14_000_000)):
        raw = raw.replace(f'={old}.000000 ', f'={sec(target+offset)} ')
    raw = raw.replace('=62.050000 ', f'={sec(target+12_050_000)} ')
    return f'ScreenProbeSync build={build} run={original[2]} boot={boot} target_us={target}\n'.encode() + raw.encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--stage-cdc', type=Path, required=True)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--optical-fixtures', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir()
    boot = json.loads((args.candidate/'verified-offline.json').read_text())['boot_tag']
    pair = json.loads(args.pair.read_text())
    build = pair['build_id']
    raw = args.stage_cdc.read_bytes()
    prefix = re.match(rb'K80 GPU PROGRESS ([0-9a-f]{32}) seq=0,', raw)
    assert prefix and prefix[1] != boot.encode()
    staged = re.search(rb',st408=([0-9a-f]+)(?:/[0-9a-f]+){9}\r\n', raw)
    assert staged
    start = int(staged[1], 16)
    raw = raw.replace(b'K80 GPU PROGRESS '+prefix[1], b'K80 GPU PROGRESS '+boot.encode())
    cdc = args.out/'synthetic-candidate.raw'
    cdc.write_bytes(raw)

    optical = args.optical_fixtures
    k80 = args.out/'synthetic-k80.stderr'
    k80.write_bytes(scheduled_log(build, boot, start-100_000, optical/'fast.stderr'))
    sheng = args.out/'synthetic-sheng.stderr'
    sheng.write_bytes(re.sub(rb'build=[0-9a-f]{32}', b'build='+build.encode(), (optical/'slow.stderr').read_bytes()))
    compare = [sys.executable, '-B', str(HERE/'compare-ios26-screen-fps.py'), '--pair', str(args.pair)]
    for name, log, clip in (('k80',k80,'fast.mkv'), ('sheng',sheng,'slow.mkv')):
        compare += [f'--{name}-log', str(log), f'--{name}-video', str(optical/clip),
                    f'--{name}-rect', '0','0','240','240']
    optical_report = args.out/'synthetic-optical.json'
    optical_report.write_bytes(subprocess.check_output(compare, timeout=45))
    report = json.loads(optical_report.read_bytes())
    assert report['comparison']['ordered_three_band_result'] == 'k80_at_least_sheng'
    assert report['comparison']['whole_panel_fps'] is None and not report['comparison']['physical_acceptance_verified']
    replay = [sys.executable, '-B', str(HERE/'inspect-ios26-screen-probe-cdc.py'), '--pair', str(args.pair),
              '--boot-tag', boot]

    def invoke(log, capture, error=None, *, report_path=optical_report):
        command = replay + ['--optical-report', str(report_path), '--app-log', str(log), str(capture)]
        child = subprocess.run(command, capture_output=True, text=True, timeout=20)
        if error:
            assert child.returncode and error in child.stderr, child.stderr
            return child.stderr.strip()
        assert child.returncode == 0, child.stderr
        return json.loads(child.stdout)

    candidate = invoke(k80, cdc)
    assert candidate['CDC_sha256'] == hashlib.sha256(raw).hexdigest()
    assert candidate['stage_summary']['staged_DSI_completions'] == 980
    assert candidate['entire_measurement_in_restored_session'] and candidate['measured_overlap_us'] == 10_000_000
    assert candidate['optical_binding']['same_build_pair_and_K80_application_log']
    assert candidate['physical_screen_fps'] is None and not candidate['device_recovery_verified']

    legacy = args.out/'synthetic-legacy.raw'
    legacy.write_bytes(re.sub(rb',st408=[0-9a-f/]+(?=\r\n)', b'', raw))
    old = invoke(k80, legacy)
    assert old['stage_summary'] is None and old['stage_summary_copies'] == 0
    assert old['measured_overlap_us'] == candidate['measured_overlap_us']

    wrong_log = args.out/'different-k80.stderr'
    wrong_log.write_bytes(b'Synthetic alternate log\n'+k80.read_bytes())
    wrong_cdc = args.out/'different-boot.raw'
    wrong_cdc.write_bytes(args.stage_cdc.read_bytes())
    wrong_stage = args.out/'different-stage-session.raw'
    wrong_stage.write_bytes(raw.replace(b',st408='+staged[1]+b'/', b',st408=1/'))
    refused = [
        invoke(wrong_log, cdc, 'different app log or build pair'),
        invoke(k80, wrong_cdc, 'progress identity'),
        invoke(k80, wrong_stage, 'counters and sustained scanout window differ'),
    ]
    report['build_pair_sha256'] = '0'*64
    changed_pair = args.out/'different-optical-pair.json'
    changed_pair.write_text(json.dumps(report))
    refused.append(invoke(k80, cdc, 'different app log or build pair', report_path=changed_pair))
    replay += ['--optical-report', str(optical_report), '--app-log', str(k80), str(cdc)]
    result = dict(passed=True, synthetic=True, scheduled_CDC=candidate, legacy_CDC=old,
                  rejected=refused, optical_command=compare, sync_command=replay, phone_access=False)
    (args.out/'result.json').write_text(json.dumps(result, indent=2)+'\n')
    print('PASS same-run optical and staged CDC replay, legacy replay, and four refused mismatches')


if __name__ == '__main__':
    main()
