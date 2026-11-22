#!/usr/bin/env python3
"""Check the compiled schedule and its application/CDC clock binding."""

import argparse
from decimal import Decimal
import json
from pathlib import Path
import runpy
import subprocess
import sys


HERE = Path(__file__).resolve().parent
SCRIPTS = HERE.parents[2]/'scripts'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel', type=Path, required=True)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--v400-archive', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir()
    src = args.kernel.resolve()/'source'
    scene = (src/'ZornUiSceneService269.cpp').read_text()
    begin = scene.index('namespace {\nnamespace Sync401 =')
    end = scene.index('SYSCTL_DECL(_kern);', begin)
    next_statement = scene.index('SYSCTL_PROC(_kern, OID_AUTO, zorn_screenprobe_window,', end)
    assert 'CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED' in scene[next_statement:next_statement+150]
    (args.out/'sysctl.inc').write_text(scene[begin:end])
    begin = scene.index('    const uint64_t nowUs = zornScreenProbeUptime401();')
    end = scene.index('    namespace Live = ZornGopLiveSession348;', begin)
    (args.out/'schedule.inc').write_text(scene[begin:end])
    command = ['xcrun', 'clang++', '-std=c++17', '-O1', '-g',
               '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
               '-I', str(src), '-I', str(args.out), str(HERE/'check.cpp'), '-o', str(args.out/'check')]
    subprocess.run(command, check=True, timeout=25)
    kernel_test = subprocess.check_output([str(args.out/'check')], text=True, timeout=10).strip()

    pair = json.loads(args.pair.read_bytes())
    assert (args.pair.parent/'source/ZornScreenProbeSync401.h').read_bytes() == (src/'ZornScreenProbeSync401.h').read_bytes()
    boot = json.loads((args.kernel/'verified-offline.json').read_bytes())['boot_tag']
    v400_proof = json.loads((args.v400_archive.parent/'result.json').read_bytes())
    v400 = v400_proof['restored']['boot_tag']
    raw = args.v400_archive.read_bytes()
    assert v400.encode() in raw
    retagged = raw.replace(v400.encode(), boot.encode())
    start = v400_proof['restored']['sustained_summary']['start_us']
    assert start > 1_000_000
    desired = start - 100_000
    app_build = pair['build_id']
    run_tag = '01234567'

    def sec(us):
        return str((Decimal(us)/1_000_000).quantize(Decimal('.000001')))

    def application(target, *, announced_boot=boot, announced_run=run_tag):
        run = f'build={app_build} run={run_tag}'
        return (f'ScreenProbeSync build={app_build} run={announced_run} boot={announced_boot} target_us={target}\n'
                f'ScreenProbe start {run} uptime={sec(target)} measure_begin={sec(target+2_000_000)} '
                f'measure_end={sec(target+12_000_000)} marker_deadline={sec(target+14_000_000)} side=960\n'
                f'ScreenProbe end {run} reason=end_presented uptime={sec(target+12_018_000)} submitted=400 skipped=1 '
                'marker_attempts=1 marker_committed=1 marker_presented=1\n'
                f'ScreenProbe drain {run} submitted=400 completed=400 presented=399 failed=0\n').encode()
    sys.path.insert(0, str(SCRIPTS))
    check = runpy.run_path(str(SCRIPTS/'inspect-ios26-screen-probe-sync.py'))['check']
    complete = check(pair, boot, application(desired), retagged)
    assert complete['entire_measurement_in_restored_session'] and complete['measured_overlap_us'] == 10_000_000
    assert complete['matched_boot_tag_from_CDC_and_application'] and not complete['device_recovery_verified']
    partial = check(pair, boot, application(start-2_100_000), retagged)
    assert not partial['entire_measurement_in_restored_session'] and partial['measured_overlap_us'] == 9_900_000

    def rejected(log, cdc, reason):
        try:
            check(pair, boot, log, cdc)
        except ValueError as error:
            assert reason in str(error), error
            return str(error)
        raise AssertionError('Invalid scheduled app/CDC pair was accepted')

    rejects = [
        rejected(application(desired, announced_boot=v400), retagged, 'identity'),
        rejected(application(desired, announced_run='abcdef01'), retagged, 'identity'),
        rejected(application(desired), b'', 'No complete CDC'),
        rejected(application(start+100_000), retagged, 'preceded the published schedule'),
        rejected(application(desired), raw, 'progress identity'),
    ]
    stdout = args.out/'result.json'
    stdout.write_text(json.dumps(dict(passed=True, simulated=True, kernel_test=kernel_test, command=command,
                    full_same_tag=complete, partial_same_tag=partial, rejected=rejects, phone_access=False),
                    indent=2)+'\n')
    print('PASS v401 sysctl ownership, schedule deadlines, and same-boot app/CDC overlap replay')


if __name__ == '__main__':
    main()
