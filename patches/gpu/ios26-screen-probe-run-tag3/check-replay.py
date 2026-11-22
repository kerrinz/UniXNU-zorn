#!/usr/bin/env python3
"""Replay same-build captures from different ScreenProbe v3 run tags."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import sys


HERE = Path(__file__).resolve().parent
BASELINE = HERE.with_name('ios26-screen-probe-window2')
PIXELS = 960 * 960
TAGS = ('01234567', '2bcdef01')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', required=True, type=Path)
    args = parser.parse_args()
    root = args.build.resolve()
    out = root / 'replay-check'
    out.mkdir()
    pair = json.loads((root / 'pair.json').read_bytes())
    frames = {name: (root / f'run-{name}.gray').read_bytes() for name in TAGS}
    assert all(len(m) == PIXELS * 7 for m in frames.values())
    a, b = frames.values()
    assert a[:PIXELS] != b[:PIXELS] and a[PIXELS:] == b[PIXELS:]
    prior = root.parent / 'window-v2/host-frames.gray'
    old = prior.read_bytes()
    # The v2 probe tested 4094 as its last frame ID. v3 reserves that range.
    assert a[PIXELS:5 * PIXELS] == old[PIXELS:5 * PIXELS]
    assert a[6 * PIXELS:] == old[6 * PIXELS:]
    first = lambda frames, index: frames[index * PIXELS:(index + 1) * PIXELS]
    measure_and_end = a[PIXELS:5 * PIXELS] + first(a, 6)
    videos = {}
    for label, raw in (
        ('run-a', first(a, 0) * 2 + measure_and_end),
        ('run-b', first(b, 0) * 2 + measure_and_end),
        ('mixed', first(a, 0) + first(b, 0) + measure_and_end),
        ('missing', measure_and_end),
        ('late', first(a, 1) + first(a, 0) + measure_and_end),
    ):
        path = out / f'{label}.mkv'
        command = ['ffmpeg', '-v', 'error', '-nostdin', '-n', '-f', 'rawvideo',
                   '-pixel_format', 'gray', '-video_size', '960x960', '-framerate', '240',
                   '-i', '-', '-c:v', 'ffv1', '-level', '3', str(path)]
        subprocess.run(command, input=raw, check=True, timeout=30)
        videos[label] = path

    fixture = runpy.run_path(str(BASELINE / 'check-replay.py'))['fixture']
    def log_for(tag):
        return fixture(pair['build_id']).replace(f"build={pair['build_id']} ", f"build={pair['build_id']} run={tag} ")

    def analyze(name, tag, video, *, role='K80_arm64e', corrupt=False):
        log = out / f'{name}.stderr'
        text = log_for(tag)
        if corrupt:
            text = text.replace(f' run={tag} ', f' run={TAGS[1]} ', 1)
        log.write_text(text)
        command = [sys.executable, '-B', str(root / 'video/inspect-run.py'), '--role', role,
                   '--log', str(log), '--rect', '0', '0', '960', '960', str(videos[video])]
        status = subprocess.run(command, capture_output=True, text=True, timeout=30)
        if corrupt:
            assert status.returncode and 'one run tag across the three' in status.stderr
            return status.stderr.strip()
        assert status.returncode == 0, status.stderr
        result = json.loads(status.stdout)
        assert result['physical_complete_panel_fps'] is None and not result['firmware_recovery_verified']
        return result

    exact = [
        analyze('matching-a', TAGS[0], 'run-a'),
        analyze('matching-b', TAGS[1], 'run-b', role='reference_arm64'),
    ]
    for tag, report in zip(TAGS, exact, strict=True):
        assert report['optical_video']['run_tags'] == {tag: 2}
        assert report['complete_app_log_with_matching_optical_brackets']
        assert report['optical_video']['last_frame_id'] == 7
    swapped = analyze('swapped', TAGS[0], 'run-b')
    assert swapped['optical_markers_consistent'] and not swapped['matching_optical_run_tag']
    negatives = {name: analyze(name, TAGS[0], name) for name in ('mixed', 'missing', 'late')}
    assert all(not value['matching_optical_run_tag'] for value in negatives.values())
    assert negatives['mixed']['optical_video']['run_tags'] == {tag: 1 for tag in TAGS}
    assert negatives['late']['optical_video']['counts']['order_violations']
    refusal = analyze('mixed-log', TAGS[0], 'run-a', corrupt=True)
    result = dict(passed=True, matched=exact, swapped=swapped, negatives=negatives, mixed_log_refusal=refusal,
                 measured_and_end_pixels_same_between_tags=True, shared_measured_v2_pixels_match=True,
                 optical_tag_engineered_from_Mac_M4_pixels=True, logs_are_synthetic=True, phone_access=False,
                 retained_v2_pixels_sha256=hashlib.sha256(old).hexdigest())
    (out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print('PASS both run tags, swapped/mixed/missing/late refusal, and v2 measured pixel equality')


if __name__ == '__main__':
    main()
