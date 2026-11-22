#!/usr/bin/env python3
"""Read optical frame IDs from a saved, axis-aligned ScreenProbe video clip."""

import argparse
from collections import Counter
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import subprocess


SIDE = 240                         # Area-downsampled by 4 from ScreenProbeGeometry.h
ORIGIN_X, CELL_WIDTH, CELL_COUNT = 18, 6, 34
BAND_CENTERS = (29, 120, 211)       # (band top + half of the band height) / 4
WARMUP, END = 0, 4095


def crc(frame):
    remainder = frame << 4
    for bit in range(15, 3, -1):
        if remainder & (1 << bit):
            remainder ^= 0x13 << (bit - 4)
    return remainder


def sample_cells(gray, y):
    means = []
    for cell in range(CELL_COUNT):
        x = ORIGIN_X + cell * CELL_WIDTH + CELL_WIDTH // 2
        means.append(sum(gray[row * SIDE + col]
                         for row in range(y - 4, y + 5)
                         for col in range(x - 2, x + 2)) / 36)
    return means


def decode_band(gray, y):
    black, *cells, lit = sample_cells(gray, y)
    contrast = lit - black
    if contrast < 24:
        return None
    # Require each bit's opposing cells to straddle a dead zone. Blended
    # exposures and blurred transitions near the threshold stay unknown.
    low, high = black + .32 * contrast, black + .68 * contrast
    word = 0
    for left, right in zip(cells[::2], cells[1::2]):
        if left >= high and right <= low:
            word <<= 1
        elif left <= low and right >= high:
            word = word << 1 | 1
        else:
            return None
    frame, check = word >> 4, word & 15
    return frame if check == crc(frame) else None


def read_ids(stream, timestamps):
    first = last = first_id = previous = None
    counts = Counter(dict(invalid=0, disagree=0, warmup=0, end=0, repeated=0, order_violations=0))
    transitions = 0
    seen = set()
    warmup_seen = end_seen = False
    for t in timestamps:
        gray = stream.read(SIDE * SIDE)
        if len(gray) != SIDE * SIDE:
            raise ValueError('Decoded frames ended before the source timestamps')
        markers = [decode_band(gray, y) for y in BAND_CENTERS]
        if None in markers:
            counts['invalid'] += 1
        elif len(set(markers)) != 1:
            counts['disagree'] += 1
        elif markers[0] == WARMUP:
            counts['warmup'] += 1
            warmup_seen |= first is None
            counts['order_violations'] += first is not None or end_seen
        elif markers[0] == END:
            counts['end'] += 1
            end_seen |= first is not None
            counts['order_violations'] += first is None
        else:
            frame = markers[0]
            if first is None:
                first, first_id = t, frame
            last = t
            counts['order_violations'] += end_seen
            if frame not in seen and previous is not None and frame > previous:
                transitions += 1
            elif frame == previous:
                counts['repeated'] += 1
            elif previous is not None:
                counts['order_violations'] += 1
            seen.add(frame)
            previous = frame
    if stream.read(1):
        raise ValueError('Decoded frames exceed the source timestamps')
    elapsed = float(last - first) if first is not None else 0
    return dict(visible_distinct_matched_ids=len(seen), monotonic_advance_events=transitions,
                first_frame_id=first_id, last_frame_id=previous,
                warmup_before_measured=warmup_seen, end_after_measured=end_seen,
                first_measured_video_pts_seconds=float(first) if first is not None else None,
                last_measured_video_pts_seconds=float(last) if last is not None else None,
                observed_id_transitions_per_second=(transitions / elapsed if elapsed and
                                                    not counts['order_violations'] else None),
                counts=dict(counts))


def inspect(video, rect):
    if video.is_symlink() or not video.is_file() or not 0 < video.stat().st_size <= 512 * 1024**2:
        raise ValueError('Expected a saved regular video clip no larger than 512 MiB')
    video = video.resolve()
    probe = ['ffprobe', '-v', 'error', '-protocol_whitelist', 'file,pipe', '-select_streams', 'v:0',
             '-show_frames', '-show_streams',
             '-show_entries', 'stream=width,height,time_base:frame=best_effort_timestamp', '-of', 'json', str(video)]
    data = json.loads(subprocess.check_output(probe, timeout=60))
    track, = data['streams']
    width, height = track['width'], track['height']
    x, y, w, h = rect
    if not (0 <= x < x + w <= width <= 8192 and 0 <= y < y + h <= height <= 8192 and w >= 136 and h >= 136):
        raise ValueError('The calibrated rectangle is outside the image or too small for the marker cells')
    base = Fraction(track['time_base'])
    stamps = [int(frame['best_effort_timestamp']) * base for frame in data['frames']]
    if (not 2 <= len(stamps) <= 16_000 or not 0 < stamps[-1] - stamps[0] <= 30
            or any(a >= b for a, b in zip(stamps, stamps[1:]))):
        raise ValueError('Expected a bounded clip with strictly increasing frame timestamps')
    filters = f'crop={w}:{h}:{x}:{y}:exact=1,scale={SIDE}:{SIDE}:flags=area,format=gray'
    command = ['ffmpeg', '-v', 'error', '-nostdin', '-timelimit', '120',
               '-protocol_whitelist', 'file,pipe', '-noautorotate',
               '-i', str(video), '-map', '0:v:0', '-an', '-vf', filters, '-fps_mode', 'passthrough',
               '-f', 'rawvideo', '-pix_fmt', 'gray', '-']
    with subprocess.Popen(command, stdout=subprocess.PIPE) as process:
        try:
            decoded = read_ids(process.stdout, stamps)
            code = process.wait(timeout=15)
        except (OSError, ValueError, subprocess.TimeoutExpired):
            process.kill()
            raise
        if code:
            raise ValueError('Camera frame decoding failed')
    with video.open('rb') as stream:
        input_sha = hashlib.file_digest(stream, 'sha256').hexdigest()
    gaps = [b - a for a, b in zip(stamps, stamps[1:])]
    return dict(input_sha256=input_sha, calibrated_rect=rect, camera_samples=len(stamps),
                camera_samples_per_second=(len(stamps) - 1) / float(stamps[-1] - stamps[0]),
                largest_camera_gap_ms=float(max(gaps) * 1000), firmware_recovery_verified=False,
                complete_panel_fps=None, phone_access=False, **decoded)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('video', type=Path)
    parser.add_argument('--rect', type=int, nargs=4, metavar=('X', 'Y', 'WIDTH', 'HEIGHT'), required=True)
    args = parser.parse_args()
    try:
        print(json.dumps(inspect(args.video, args.rect), indent=2))
    except (OSError, TypeError, ValueError, KeyError, ZeroDivisionError, subprocess.SubprocessError) as exc:
        parser.exit(1, f'{exc}\n')


if __name__ == '__main__':
    main()
