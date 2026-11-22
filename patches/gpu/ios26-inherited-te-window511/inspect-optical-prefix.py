#!/usr/bin/env python3
"""Compare camera markers only inside the confirmed dynamic 2-TE prefix."""
import argparse
from fractions import Fraction
import json
from pathlib import Path
import runpy
import subprocess


quorum = runpy.run_path(Path(__file__).resolve().parents[1] /
                       'ios26-discard-replaced-overlay496/inspect-marker-quorum.py')
shared = quorum['shared']


def inspect(video, evidence, segments):
    capture = json.loads(evidence.read_text())
    session = capture['cdc']['sustained_DSI']
    dynamic = capture['dynamic_two_te']
    completed = session['completed']
    if (not dynamic or not dynamic['completed'] or not dynamic['copies']
            or session['result'] not in ('restored', 'transfer_uncertain', 'restore_uncertain')
            or not 0 < dynamic['completed'] < completed < 2048):
        raise ValueError('Missing verified 2-TE completion prefix')
    if (not video.is_file() or video.is_symlink() or video.stat().st_size > 64 * 1024**2
            or shared['digest'](video) != capture['camera']['video']['sha256']):
        raise ValueError('Video does not match the verified trial')
    boot = bytes.fromhex(capture['boot_tag'])
    if len(boot) != 16:
        raise ValueError('Invalid boot identity')

    minimum_id = completed - dynamic['completed'] + 1
    cutover = capture['overlay_cutover']
    marked = cutover.get('marked_completions')
    if marked is None:
        marked = (cutover.get('observation') or {}).get('marked_completions', completed)
    maximum_id = min(completed, marked)
    boot_tag = int.from_bytes(boot[:3], 'little') & ((1 << 18) - 1)
    probe = json.loads(subprocess.check_output(
        ['ffprobe', '-v', 'error', '-select_streams', 'v:0', '-show_entries',
         'stream=width,height,time_base:frame=pts', '-show_frames', '-show_streams',
         '-of', 'json', str(video)], timeout=30))
    track, = probe['streams']
    width, height = track['width'], track['height']
    ticks = Fraction(track['time_base'])
    stamps = [int(row['pts']) * ticks for row in probe['frames']]
    if (not 2 <= len(stamps) <= 8000 or not 1 <= width <= 1280 or not 1 <= height <= 720
            or any(a >= b for a, b in zip(stamps, stamps[1:]))):
        raise ValueError('Unsupported optical stream')

    centers = shared['band_centers'](segments, width, height)
    observations = []
    command = ['ffmpeg', '-v', 'error', '-nostdin', '-noautorotate', '-i', str(video),
               '-an', '-f', 'rawvideo', '-pix_fmt', 'gray', '-fps_mode', 'passthrough',
               '-enc_time_base', '1:1000000', '-']
    with subprocess.Popen(command, stdout=subprocess.PIPE) as decoder:
        try:
            for stamp in stamps:
                frame = decoder.stdout.read(width * height)
                if len(frame) != width * height:
                    raise ValueError('Decoded frame count differs from archived PTS')
                strips = [quorum['strip_id'](frame, width, cells, band, boot_tag)
                          for band, cells in enumerate(centers)]
                observations.append((stamp, tuple(frame_id if frame_id is not None and
                                      minimum_id <= frame_id <= maximum_id else None
                                      for frame_id in strips)))
            if decoder.stdout.read(1) or decoder.wait(timeout=10):
                raise ValueError('Unexpected trailing video data or FFmpeg failure')
        except BaseException:
            decoder.kill()
            raise

    strict, bracketed, counts = quorum['bracketed_samples'](observations, completed)

    def first_visibility_bounds(samples):
        if not samples:
            raise ValueError('No physically observed frames in the verified 2-TE prefix')
        first_visibility = [samples[0]]
        for stamp, frame_id in samples[1:]:
            if frame_id != first_visibility[-1][1]:
                first_visibility.append((stamp, frame_id))
        return shared['bounds'](first_visibility)

    return dict(boot_tag=capture['boot_tag'], video_sha256=capture['camera']['video']['sha256'],
                segments=segments, confirmed_prefix=[minimum_id, maximum_id], scanout_result=session['result'],
                camera_frame_count=len(stamps), three_strip_samples=len(strict), accepted_samples=len(bracketed),
                counters=counts, strict=first_visibility_bounds(strict), bracketed=first_visibility_bounds(bracketed),
                whole_screen_fps_measured=False, matched_application_workload=False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('video', type=Path)
    parser.add_argument('evidence', type=Path)
    parser.add_argument('--segment', nargs=4, type=int, action='append', required=True)
    args = parser.parse_args()
    if len(args.segment) != 3:
        parser.error('Expected three ordered strips')
    print(json.dumps(inspect(args.video, args.evidence, args.segment), indent=2))
