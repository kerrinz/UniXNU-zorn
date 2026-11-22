#!/usr/bin/env python3
"""Test optical decoding against frames produced by the host Metal encoder."""

import argparse
import json
from pathlib import Path
import runpy
import subprocess


SIDE = 960
PIXELS = SIDE * SIDE
EXPECTED_IDS = (0, 1, 1, 2, 7, 4094, 4095)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--frames', required=True, type=Path, help='Seven raw grayscale frames from check-render.mm')
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    args.out.mkdir()
    blob = args.frames.read_bytes()
    assert len(blob) == PIXELS * len(EXPECTED_IDS)
    pictures = [blob[index:index + PIXELS] for index in range(0, len(blob), PIXELS)]
    inspect = runpy.run_path(str(Path(__file__).with_name('inspect-ios26-screen-probe.py')))['inspect']

    def encode(name, frames):
        target = args.out / f'{name}.mkv'
        subprocess.run(['ffmpeg', '-v', 'error', '-nostdin', '-n', '-f', 'rawvideo',
                        '-pixel_format', 'gray', '-video_size', f'{SIDE}x{SIDE}', '-framerate', '240',
                        '-i', '-', '-c:v', 'ffv1', '-level', '3', str(target)],
                       input=b''.join(frames), timeout=30, check=True)
        return inspect(target, (0, 0, SIDE, SIDE))

    clean = encode('host-metal', pictures)
    assert clean['visible_distinct_matched_ids'] == 4 and clean['monotonic_advance_events'] == 3
    assert clean['first_frame_id'] == 1 and clean['last_frame_id'] == 4094
    assert clean['warmup_before_measured'] and clean['end_after_measured']
    assert clean['counts']['repeated'] == 1 and clean['counts']['invalid'] == 0
    assert clean['counts']['disagree'] == 0 and clean['counts']['order_violations'] == 0
    assert clean['complete_panel_fps'] is None
    # Produce an image that carries two valid IDs, and a separate corrupted
    # marker whose first bit is flipped without a corresponding CRC update.
    split = 390 * SIDE
    mixed = pictures[1][:split] + pictures[3][split:]
    damaged = bytearray(pictures[1])
    for row in range(80, 150):
        offset = row * SIDE + 96
        a, b = damaged[offset:offset + 24], damaged[offset + 24:offset + 48]
        damaged[offset:offset + 48] = b + a
    negative = encode('mixed-corrupt-and-reordered',
                      [pictures[0], pictures[3], mixed, damaged, pictures[1], pictures[-1]])
    assert negative['counts']['disagree'] == 1 and negative['counts']['invalid'] == 1
    assert negative['counts']['order_violations'] == 1
    assert negative['observed_id_transitions_per_second'] is None
    with (args.out / 'result.json').open('x') as output:
        json.dump(dict(passed=True, offscreen_host_video=True, expected_host_frames=EXPECTED_IDS,
                       clean=clean, negative=negative, phone_access=False), output, indent=2)
        output.write('\n')
    print('PASS Metal-rendered marker readback, framing, mixed bands, CRC, and ordering')


if __name__ == '__main__':
    main()
