#!/usr/bin/env python3
"""Check the ScreenProbe comparison with bounded synthetic optical archives."""

import argparse
from fractions import Fraction
import io
import json
from pathlib import Path
import runpy
import subprocess
import sys


HERE = Path(__file__).resolve().parent


def render(codec, codes):
    side = codec['SIDE']
    image = bytearray(side * side)
    for y, code in zip(codec['BAND_CENTERS'], codes, strict=True):
        word = (code << 4) | codec['crc'](code)
        values = [16]
        for shift in range(15, -1, -1):
            values.extend((16, 235) if word & (1 << shift) else (235, 16))
        values.append(235)
        row = b''.join(bytes([value]) * codec['CELL_WIDTH'] for value in values)
        for line in range(y - 4, y + 5):
            start = line * side + codec['ORIGIN_X']
            image[start:start + len(row)] = row
    return image


def log_for(path, build, tag, submitted, frame_timing):
    run = f'build={build} run={tag:08x}'
    text = (f'ScreenProbe start {run} uptime=50.000000 measure_begin=52.000000 '
                    'measure_end=62.000000 marker_deadline=64.000000 side=960\n'
                    f'ScreenProbe end {run} reason=end_presented uptime=62.050000 submitted={submitted} '
                    'skipped=0 marker_attempts=1 marker_committed=1 marker_presented=1\n'
                    f'ScreenProbe drain {run} submitted={submitted} completed={submitted} '
                    f'presented={submitted} failed=0\n')
    if frame_timing:
        for index in range(submitted):
            commit = 52_000_000 + index * 10_000_000 // submitted
            text += (f'ScreenProbeFrame {run} id={index + 1} submit_us={commit} '
                     f'complete_us={commit + 1_000} present_us={commit + 5_000}\n')
    path.write_text(text)



def clip_for(path, codec, tag, repeat, fault=None, measured_samples=200):
    side = codec['SIDE']
    command = ['ffmpeg', '-v', 'error', '-nostdin', '-n', '-f', 'rawvideo', '-pixel_format',
               'gray', '-video_size', f'{side}x{side}', '-framerate', '20', '-i', '-',
               '-c:v', 'ffv1', '-level', '3', str(path)]
    warmup = render(codec, tuple(2048 + ((tag >> (10 * j)) & 1023) for j in range(3)))
    end = render(codec, (codec['END'],)*3)
    with subprocess.Popen(command, stdin=subprocess.PIPE) as ffmpeg:
        try:
            for _ in range(20):
                ffmpeg.stdin.write(warmup)
            for i in range(measured_samples):
                code = 1 + i // repeat
                if fault == 'bad_order' and i == 80:
                    code -= 5
                codes = (code, code, code)
                if fault == 'unmatched' and 60 <= i < 63:
                    codes = (code, code+1, code)
                ffmpeg.stdin.write(render(codec, codes))
            for _ in range(4):
                ffmpeg.stdin.write(end)
            ffmpeg.stdin.close()
            assert ffmpeg.wait(timeout=20) == 0
        except (OSError, subprocess.TimeoutExpired):
            ffmpeg.kill()
            ffmpeg.wait()
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True)
    pair = json.loads(args.pair.read_bytes())
    codec = runpy.run_path(str(HERE/'inspect-ios26-screen-probe.py'))
    comparator = HERE/'compare-ios26-screen-fps.py'
    verify = runpy.run_path(str(comparator))
    actual = {}
    for label, tag, repeat, fault in (('fast', 0x01234567, 1, None), ('slow', 0x2bcdef01, 2, None),
            ('ambiguous', 0x1a2b3c4d, 1, 'unmatched'), ('wrong_order', 0x12345678, 1, 'bad_order')):
        log, clip = args.out/f'{label}.stderr', args.out/f'{label}.mkv'
        log_for(log, pair['build_id'], tag, 200 // repeat, pair.get('frame_timing_version'))
        clip_for(clip, codec, tag, repeat, fault)
        actual[label] = (log,clip)

    def invoke(a, b, error=None, sheng_side='240', k80_rotation=0):
        command = [sys.executable, '-B', str(comparator), '--pair', str(args.pair)]
        for role, (log, clip), side in zip(('k80','sheng'), (a,b), ('240', sheng_side), strict=True):
            command.extend([f'--{role}-log', str(log), f'--{role}-video', str(clip),
                            f'--{role}-rect','0','0',side,side])
        if k80_rotation:
            command.extend(['--k80-rotate', str(k80_rotation)])
        status = subprocess.run(command, capture_output=True, text=True, timeout=40)
        if error:
            assert status.returncode and error in status.stderr, status.stderr
            return status.stderr.strip()
        assert status.returncode == 0, status.stderr
        report = json.loads(status.stdout)
        assert report['comparison']['whole_panel_fps'] is None
        assert not report['comparison']['physical_acceptance_verified'] and not report['phone_access']
        return report

    fast, slow, ambiguous, bad = (actual[name] for name in ('fast','slow','ambiguous','wrong_order'))
    above = invoke(fast, slow)
    assert above['comparison']['ordered_three_band_result'] == 'k80_at_least_sheng'
    assert above['comparison']['ordered_advance_difference'] == [80,80]
    rotated = args.out/'fast-rotated.mkv'
    subprocess.run(['ffmpeg', '-v', 'error', '-nostdin', '-n', '-i', str(fast[1]), '-vf',
                    'transpose=cclock', '-fps_mode', 'passthrough', '-c:v', 'ffv1', str(rotated)],
                   check=True, timeout=20)
    corrected = invoke((fast[0], rotated), slow, k80_rotation=90)
    assert corrected['K80']['rotation_clockwise'] == 90
    assert corrected['K80']['interval'] == above['K80']['interval']
    assert corrected['comparison'] == above['comparison']
    below = invoke(slow, fast)
    assert below['comparison']['ordered_advance_difference'] == [-80,-80]
    assert below['comparison']['ordered_three_band_result'] == 'k80_below_sheng'
    overlap = invoke(ambiguous, fast)
    assert overlap['K80']['interval']['in_window_band_disagreement'] == 3
    assert overlap['comparison']['ordered_advance_difference'] == [-3,0]
    assert overlap['comparison']['ordered_three_band_result'] == 'overlap'
    invalid = dict(reused=invoke(fast, fast, 'distinct run tags'),
                   mismatched=invoke((fast[0],slow[1]), slow, 'Unexpected ScreenProbe run tag'),
                   late_order=invoke(fast, bad, 'frame order'))
    short = (args.out/'short.stderr', args.out/'short.mkv')
    short_tag = 0x012fedcb
    log_for(short[0], pair['build_id'], short_tag, 60, pair.get('frame_timing_version'))
    clip_for(short[1], codec, short_tag, 1, measured_samples=60)
    invalid['short'] = invoke(fast, short, 'does not cover the fixed optical window')
    if pair.get('frame_timing_version'):
        missing = args.out/'missing-frame.stderr'
        rows = fast[0].read_bytes().splitlines(keepends=True)
        first_frame = next(i for i, row in enumerate(rows) if row.startswith(b'ScreenProbeFrame '))
        missing.write_bytes(b''.join(rows[:first_frame] + rows[first_frame + 1:]))
        invalid['missing_frame_timing'] = invoke((missing, fast[1]), slow,
                                                 'Frame timing count differs from committed drawables')

    # Boundary samples surround exactly eight seconds even when the camera
    # missed several IDs. The possible ceiling expands with the missing IDs.
    points = [(Fraction(t), code) for t,code in (('0',1), ('0.9',2), ('1.1',5), ('6',7), ('8.9',10), ('9.1',14))]
    interval = verify['bounds']([time for time,_ in points], points, [(Fraction('2'), 'unreadable')])
    assert interval['outer_valid_ids'] == [2,14] and interval['confirmed_advances'] == 2
    assert interval['ordered_possible_advances'] == 12 and interval['in_window_unreadable'] == 1

    # Reuse the pinned decoder with the existing synthetic regression frame codes.
    stamp = Fraction(0)
    raw = render(codec, (1,1,1))
    assert all(codec['decode_band'](raw, y)==1 for y in codec['BAND_CENTERS'])
    try:
        verify['scan_markers'](io.BytesIO(raw), [stamp], codec, 1, 200)
    except ValueError as error:
        assert 'run boundary' in str(error)
    else:
        raise AssertionError('Measured frame without warmup was accepted')
    result = dict(passed=True, synthetic=True, positive=above, negative=below, overlap=overlap,
                  rotated_optical_clip=corrected,
                  missing_ids_widened_bounds=interval, rejected=invalid, phone_access=False)
    (args.out/'result.json').write_text(json.dumps(result, indent=2)+'\n')
    print('PASS fixed optical windows, pace differences, missing coverage, and exact run identities')


if __name__ == '__main__':
    main()
