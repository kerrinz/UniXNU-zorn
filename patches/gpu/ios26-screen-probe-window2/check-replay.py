#!/usr/bin/env python3
"""Check the archived-window CLI with real offscreen pixels and synthetic app log records."""
import argparse
import json
from pathlib import Path
import subprocess
import sys


HERE = Path(__file__).resolve().parent
INSPECT = HERE.parents[2] / 'scripts/inspect-ios26-screen-probe-window.py'
SIDE = 960
PIXELS = SIDE * SIDE


def fixture(build, *, submitted=7, completed=7, reason='end_presented',
            stop='112.300000', committed=1, marker=1):
    return (
        f'ScreenProbe start build={build} uptime=100.000000 measure_begin=102.000000 '
        'measure_end=112.000000 marker_deadline=114.000000 side=960\n'
        f'ScreenProbe end build={build} reason={reason} uptime={stop} submitted={submitted} skipped=3 '
        f'marker_attempts=2 marker_committed={committed} marker_presented={marker}\n'
        f'ScreenProbe drain build={build} submitted={submitted} completed={completed} '
        f'presented={completed} failed=0\n'
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--frames', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir()
    pair = json.loads(args.pair.read_bytes())
    build = pair['build_id']
    pixels = args.frames.read_bytes()
    assert len(pixels) == PIXELS * 7

    videos = {}
    for name, indexes in (('bracketed', (0, 1, 2, 3, 4, 6)), ('without-end', (0, 1, 2, 3, 4))):
        output = args.out / f'{name}.mkv'
        command = ['ffmpeg', '-v', 'error', '-nostdin', '-n', '-f', 'rawvideo', '-pixel_format', 'gray',
                   '-video_size', f'{SIDE}x{SIDE}', '-framerate', '240', '-i', '-',
                   '-c:v', 'ffv1', '-level', '3', str(output)]
        buffer = b''.join(pixels[i * PIXELS:(i + 1) * PIXELS] for i in indexes)
        subprocess.run(command, input=buffer, timeout=30, check=True)
        videos[name] = output

    def replay(name, log, *, video='bracketed', role='K80_arm64e', error=None):
        path = args.out / f'{name}.stderr'
        path.write_text(log)
        command = [sys.executable, '-B', str(INSPECT), '--pair', str(args.pair),
                   '--role', role, '--log', str(path), '--rect', '0', '0', str(SIDE), str(SIDE),
                   str(videos[video])]
        result = subprocess.run(command, capture_output=True, text=True, timeout=30)
        if error is not None:
            assert result.returncode and error in result.stderr, result.stderr
            return result.stderr.strip()
        assert result.returncode == 0, result.stderr
        report = json.loads(result.stdout)
        assert report['physical_complete_panel_fps'] is None
        assert not report['recorded_run_identity_independently_verified']
        return report

    valid = fixture(build)
    clean = replay('paired-k80', valid)
    reference = replay('paired-reference', valid, role='reference_arm64')
    for report in (clean, reference):
        assert report['complete_app_log_with_optical_brackets']
        assert report['optical_video']['last_frame_id'] == 7
    incomplete = replay('missing-marker', valid, video='without-end')
    assert not incomplete['optical_markers_consistent']
    mismatch = replay('mismatched-frame-count', fixture(build, submitted=3, completed=3))
    assert not mismatch['optical_markers_consistent']
    undrained = replay('partial-command-drain', fixture(build, completed=5))
    assert undrained['optical_markers_consistent'] and not undrained['complete_app_log_with_optical_brackets']
    unavailable = replay('no-drawable', fixture(build, reason='end_marker_unavailable',
                         stop='114.000000', committed=0, marker=0), video='without-end')
    assert not unavailable['application_window']['marker_committed']
    unpresented = replay('no-presented-callback', fixture(build, reason='end_marker_not_presented',
                         stop='114.100000', marker=0), video='without-end')
    assert unpresented['application_window']['marker_committed']
    assert not unpresented['application_window']['marker_presented_in_time']
    refusals = [
        replay('wrong-build', valid.replace(build, '0' * 32, 1), error='log build ID differs'),
        replay('duplicate-run', valid + valid, error='single complete ScreenProbe'),
        replay('early-timeout', fixture(build, reason='end_marker_unavailable', committed=0, marker=0),
               error='before its deadline'),
    ]
    evidence = dict(passed=True, host_offscreen_video=True, synthetic_application_stderr=True, clean=clean,
                    reference=reference, incomplete=incomplete, frame_count_mismatch=mismatch,
                    undrained=undrained, unavailable=unavailable, unpresented=unpresented, refusals=refusals,
                    phone_access=False)
    (args.out / 'result.json').write_text(json.dumps(evidence, indent=2) + '\n')
    print('PASS both ABI receipts, marker/drop/timeout/digest controls and optical bracket replay')


if __name__ == '__main__':
    main()
