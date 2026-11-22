#!/usr/bin/env python3
"""Align a user recording to v501 using its unobstructed middle overlay strip."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

WIDTH, HEIGHT = 1386, 640
X, Y, DX, DY = 622, 476, 9, -13
START, SPAN, SAMPLES_PER_SECOND = 5, 10, 2
CELLS = 21


def decode(frame, offset, tag_bits):
    values = [frame[offset + (Y + i * DY) * WIDTH + X + i * DX] for i in range(CELLS)]
    white, black = values[0], values[-1]
    if white < 200 or black > 100 or white - black < 110:
        return None
    midpoint = (white + black) // 2
    if any(abs(value - midpoint) < 30 for value in values[1:-1]):
        return None
    data = sum((value > midpoint) << i for i, value in enumerate(values[1:18]))
    crc = 1  # middle optical strip
    for i in range(17):
        crc = (crc >> 1) ^ (3 if (crc ^ (data >> i)) & 1 else 0)
    observed = sum((value > midpoint) << i for i, value in enumerate(values[18:20]))
    if observed != crc or data >> 11 != tag_bits:
        return None
    return data & 2047


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('video', type=Path)
    cli.add_argument('verified_archive', type=Path)
    args = cli.parse_args()
    report = json.loads(args.verified_archive.read_text())
    tag = bytes.fromhex(report['boot_tag'])
    if report['version'] != 501 or len(tag) != 16:
        raise ValueError('Expected exact v501 boot evidence')
    tag_bits = int.from_bytes(tag[:3], 'little') >> 6 & 63
    cutover = report['overlay_cutover']
    cadence = report['confirmed_DSI_and_RGB_changes_by_second']
    raw = subprocess.check_output([
        'ffmpeg', '-v', 'error', '-ss', str(START), '-i', str(args.video), '-t', str(SPAN),
        '-an', '-vf', f'fps={SAMPLES_PER_SECOND},scale={WIDTH}:{HEIGHT},format=gray', '-pix_fmt', 'gray',
        '-c:v', 'rawvideo', '-f', 'rawvideo', '-',
    ], timeout=30)
    frame_size = WIDTH * HEIGHT
    if len(raw) != frame_size * SPAN * SAMPLES_PER_SECOND:
        raise ValueError('Unexpected playback sample count')
    events = []
    for i, offset in enumerate(range(0, len(raw), frame_size)):
        frame = decode(raw, offset, tag_bits)
        if frame is not None and 0 < frame <= cutover['marked_completions']:
            events.append((START + i / SAMPLES_PER_SECOND, frame))
    if len(events) < 6 or any(b <= a for (_, a), (_, b) in zip(events, events[1:])):
        raise ValueError('Insufficient coherent middle-strip frame IDs')

    # A completed ID can remain visible between two transfers. Internal
    # timestamps are available by bin, so use the next ID's bin as the
    # latest possible scanout bound and preserve the camera sampling error.
    def bin_for(frame):
        end = 0
        for row in cadence['bins']:
            end += row['completed_DSI']
            if frame <= end:
                return row['second']
        raise ValueError('Optical frame ID exceeds verified session')
    events = [dict(clip_sample_s=t, frame_id=frame,
                   completed_bin=bin_for(frame), next_completion_bin=bin_for(frame + 1))
              for t, frame in events]
    lower = max(event['clip_sample_s'] - event['next_completion_bin'] - 1 for event in events)
    upper = min(event['clip_sample_s'] - event['completed_bin'] for event in events)
    if upper < lower or upper - lower > 1.5:
        raise ValueError('Optical IDs do not fit the boot cadence')
    with args.video.open('rb') as clip:
        digest = hashlib.file_digest(clip, 'sha256').hexdigest()
    print(json.dumps(dict(video_sha256=digest, video_bytes=args.video.stat().st_size,
        boot_tag=report['boot_tag'], strip='middle, six tag bits and two check bits',
        left_x=X, left_y=Y, step_x=DX, step_y=DY, sampled_interval_hz=SAMPLES_PER_SECOND,
        events=events, session_start_clip_s_before_sample_uncertainty=[lower, upper],
        whole_screen_fps_measured=False), indent=2))


if __name__ == '__main__':
    main()
