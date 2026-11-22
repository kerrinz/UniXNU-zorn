#!/usr/bin/env python3
"""Check compiled pacing counters, the exact writer, and archived-log validation."""

import argparse
import json
from pathlib import Path
import re
import runpy
import subprocess
import sys


HERE = Path(__file__).resolve().parent
SCRIPTS = HERE.parents[2]/'scripts'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--fixture-log', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir()
    pair = json.loads(args.pair.read_text())
    build = pair['build_id']
    source = args.pair.parent/'source'
    app = (source/'ScreenProbe.mm').read_text()
    begin = app.index('    fprintf(stderr, "ScreenProbePacing ')
    end = app.index('    // Snapshot asynchronous completion',begin)
    (args.out/'emit.inc').write_text(app[begin:end])
    assert app.count('_pacing.tick(uptimeUs(now))') == 1
    assert app.count('_pacing.drawable(began, uptimeUs(CACurrentMediaTime()))') == 1
    assert app.count('_pacing.result(outcome)') == 1
    executable = args.out/'fixture'
    command = ['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror',
               '-fsanitize=address,undefined','-fno-sanitize-recover=all',
               '-I',str(source),'-I',str(args.out),f'-DSCREEN_PROBE_BUILD_ID="{build}"',
               str(HERE/'check.cpp'),'-o',str(executable)]
    subprocess.run(command,check=True)
    pacing = subprocess.check_output([str(executable)],stderr=subprocess.STDOUT)
    raw = re.sub(rb'build=[0-9a-f]{32}', b'build='+build.encode(), args.fixture_log.read_bytes())
    app_log = raw.replace(b'skipped=0 ',b'skipped=4 ')+pacing
    path = args.out/'synthetic-paced.stderr'
    path.write_bytes(app_log)
    parser_path = SCRIPTS/'inspect-ios26-screen-probe-pacing.py'
    invocation = [sys.executable,'-B',str(parser_path),'--role','K80_arm64e','--pair',str(args.pair),str(path)]
    report = json.loads(subprocess.check_output(invocation))
    assert report['application_window']['completed_measurement_and_marker']
    assert report['pacing']['callbacks']==204 and report['pacing']['drawable_max_us']==450
    assert report['physical_screen_fps'] is None and 20<report['callback_rate_over_observed_span']<21

    check = runpy.run_path(str(parser_path))['check']
    rejected = []
    for raw, text in (
        (app_log+pacing, 'identity'),
        (app_log.replace(b'run=01234567 callbacks',b'run=01234568 callbacks'), 'identity'),
        (app_log.replace(b'busy=1 ',b'busy=0 '), 'submission counts'),
        (app_log.replace(b'first_us=52000000',b'first_us=51000000'), 'timestamps'),
        (app_log.replace(b'drawable_max_us=450',b'drawable_max_us=4491'), 'wait totals'),
    ):
        try:
            check(pair,'K80_arm64e',raw)
        except ValueError as error:
            assert text in str(error),error
            rejected.append(str(error))
        else:
            raise AssertionError('Malformed pacing report passed')
    (args.out/'result.json').write_text(json.dumps(dict(passed=True,synthetic=True,report=report,
        refused=rejected,build_command=command,replay=invocation,phone_access=False),indent=2)+'\n')
    print('PASS compiled pacing summary and five malformed-log checks')


if __name__ == '__main__':
    main()
