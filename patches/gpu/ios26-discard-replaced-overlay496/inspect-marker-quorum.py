#!/usr/bin/env python3
"""Recover physical marker advances bracketed by three-strip observations."""
import argparse
from collections import Counter
from fractions import Fraction
import json
from pathlib import Path
import runpy
import statistics
import subprocess

shared = runpy.run_path(Path(__file__).resolve().parents[1] /
                        'ios26-optical-present-markers486/inspect-optical.py')


def strip_id(frame, width, centers, band, boot_tag):
    luma = [statistics.median(frame[(y + dy) * width + x + dx]
                             for dy in (-1, 0, 1) for dx in (-1, 0, 1)) for x, y in centers]
    white, black = luma[0], luma[-1]
    contrast = white - black
    if contrast < 36:
        return None
    midpoint = (white + black) / 2
    if any(abs(level - midpoint) < contrast / 8 for level in luma[1:-1]):
        return None
    data = sum((level > midpoint) << bit for bit, level in enumerate(luma[1:18]))
    if data >> 11 != (boot_tag >> (6 * band)) & 63:
        return None
    crc = band
    for bit in range(17):
        crc = (crc >> 1) ^ (3 if (crc ^ (data >> bit)) & 1 else 0)
    observed_crc = sum((level > midpoint) << bit for bit, level in enumerate(luma[18:20]))
    frame_id = data & 2047
    return frame_id if frame_id and observed_crc == crc else None


def bracketed_samples(observations, completed):
    anchors, accepted, pending = [], [], []
    counts = Counter()
    for stamp, strips in observations:
        valid = [value for value in strips if value is not None]
        if len(valid) < 2:
            continue
        if len(set(valid)) != 1:
            counts['conflicting_strip_samples'] += 1
            continue
        frame_id = valid[0]
        if not 0 < frame_id <= completed:
            raise ValueError('Optical marker exceeds same-boot DSI completions')
        if len(valid) == 2:
            if anchors:
                pending.append((stamp, frame_id))
            continue
        if anchors:
            prior = anchors[-1][1]
            if frame_id < prior:
                raise ValueError('Three-strip frame IDs went backwards')
            if all(prior <= value <= frame_id for _, value in pending) and all(
                    a[1] <= b[1] for a, b in zip(pending, pending[1:])):
                accepted.extend(pending)
                counts['accepted_two_strip_samples'] += len(pending)
            else:
                counts['rejected_two_strip_samples'] += len(pending)
        anchors.append((stamp, frame_id))
        accepted.append((stamp, frame_id))
        pending = []
    return anchors, accepted, dict(counts)


def inspect(video, evidence, segments, version):
    capture = json.loads(evidence.read_text())
    session = capture['cdc']['sustained_DSI']
    completed = session['completed']
    if session['result'] != 'restored' or not 0 < completed < 2048:
        raise ValueError('Expected a restored DSI session')
    if (not video.is_file() or video.is_symlink() or video.stat().st_size > 64 * 1024**2
            or shared['digest'](video) != capture['camera']['video']['sha256']):
        raise ValueError('Video does not match the trial archive')
    identity = bytes.fromhex(capture['boot_tag'])
    if len(identity) != 16 or capture['version'] != version:
        raise ValueError('Expected the selected build identity')
    boot_tag = int.from_bytes(identity[:3], 'little') & ((1 << 18) - 1)
    probe = ['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries',
             'stream=width,height,time_base:frame=pts', '-show_frames', '-show_streams',
             '-of', 'json', str(video)]
    report = json.loads(subprocess.check_output(probe, timeout=30))
    track, = report['streams']
    width, height = track['width'], track['height']
    ticks = Fraction(track['time_base'])
    stamps = [int(row['pts']) * ticks for row in report['frames']]
    if (not 2 <= len(stamps) <= 8000 or not 1 <= width <= 1280 or not 1 <= height <= 720
            or any(a >= b for a, b in zip(stamps, stamps[1:]))):
        raise ValueError('Video has an unsupported size or PTS sequence')
    centers = shared['band_centers'](segments, width, height)
    command = ['ffmpeg', '-v', 'error', '-nostdin', '-noautorotate', '-i', str(video), '-an',
               '-f', 'rawvideo', '-pix_fmt', 'gray', '-fps_mode', 'passthrough',
               '-enc_time_base', '1:1000000', '-']
    observations = []
    with subprocess.Popen(command, stdout=subprocess.PIPE) as decoder:
        try:
            for stamp in stamps:
                frame = decoder.stdout.read(width * height)
                if len(frame) != width * height:
                    raise ValueError('Decoded frame count differs from archived PTS')
                ids = tuple(strip_id(frame, width, cells, band, boot_tag) for band, cells in enumerate(centers))
                observations.append((stamp, ids))
            if decoder.stdout.read(1) or decoder.wait(timeout=10):
                raise ValueError('Unexpected trailing decoded data or FFmpeg failure')
        except BaseException:
            decoder.kill()
            raise
    strict, expanded, counts = bracketed_samples(observations, completed)
    return dict(version=version, boot_tag=capture['boot_tag'], dsi_completions=completed,
                video_sha256=capture['camera']['video']['sha256'], pts_samples=len(stamps),
                segments=segments, three_strip_samples=len(strict), total_accepted_samples=len(expanded),
                counters=counts, strict=shared['bounds'](strict), bracketed=shared['bounds'](expanded),
                whole_screen_fps_measured=False, matched_application_workload=False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('video', type=Path)
    parser.add_argument('evidence', type=Path)
    parser.add_argument('--expected-version', type=int, choices=range(493, 497), required=True)
    parser.add_argument('--segment', nargs=4, type=int, action='append', required=True)
    args = parser.parse_args()
    if len(args.segment) != shared['BANDS']:
        parser.error('Supply the three segments in display top-to-bottom order')
    print(json.dumps(inspect(args.video, args.evidence, args.segment, args.expected_version), indent=2))
