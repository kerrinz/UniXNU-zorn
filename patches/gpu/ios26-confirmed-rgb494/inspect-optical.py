#!/usr/bin/env python3
"""Extract physical scanout marker bounds from an exact K80 trial video."""
import argparse
from fractions import Fraction
import json
from pathlib import Path
import runpy
import subprocess

# Keep the same physical marker checks as the original device verifier.
marker = runpy.run_path(Path(__file__).resolve().parents[1] /
                       'ios26-optical-present-markers486/inspect-optical.py')
BANDS = marker['BANDS']
band_centers = marker['band_centers']
decode = marker['decode']
digest = marker['digest']
bounds = marker['bounds']


def inspect(video, evidence, segments, version):
    capture = json.loads(evidence.read_text())
    session = capture['cdc']['sustained_DSI']
    if session['result'] != 'restored' or not 0 < session['completed'] < 2048:
        raise ValueError('The DSI session did not establish a count and complete recovery')
    if (not video.is_file() or video.is_symlink() or video.stat().st_size > 64*1024**2
            or digest(video) != capture['camera']['video']['sha256']):
        raise ValueError('Video does not match the trial archive')
    identity = bytes.fromhex(capture['boot_tag'])
    if len(identity) != 16 or capture['version'] != version:
        raise ValueError('Expected the optical marker build identity')
    run_tag = int.from_bytes(identity[:3],'little') & ((1<<18)-1)
    probe = ['ffprobe','-v','error','-select_streams','v:0','-show_entries',
             'stream=width,height,time_base:frame=pts','-show_frames','-show_streams',
             '-of','json',str(video)]
    report = json.loads(subprocess.check_output(probe,timeout=30))
    track, = report['streams']
    width,height = track['width'],track['height']
    ticks = Fraction(track['time_base'])
    stamps = [int(r['pts'])*ticks for r in report['frames']]
    if (not 2 <= len(stamps) <= 8000 or not 1 <= width <= 1280 or not 1 <= height <= 720
            or any(a >= b for a,b in zip(stamps,stamps[1:]))):
        raise ValueError('Video has an unsupported size or PTS sequence')
    centers = band_centers(segments,width,height)
    command = ['ffmpeg','-v','error','-nostdin','-noautorotate','-i',str(video),'-an',
               '-f','rawvideo','-pix_fmt','gray','-fps_mode','passthrough','-enc_time_base','1:1000000','-']
    samples = []
    with subprocess.Popen(command,stdout=subprocess.PIPE) as decoder:
        try:
            for stamp in stamps:
                data = decoder.stdout.read(width*height)
                if len(data) != width*height:
                    raise ValueError('Decoded frame count differs from archived PTS')
                visible = decode(data,width,centers,run_tag)
                if visible is not None:
                    if visible > session['completed']:
                        raise ValueError('Optical marker exceeds same-boot DSI completions')
                    samples.append((stamp,visible))
            if decoder.stdout.read(1) or decoder.wait(timeout=10):
                raise ValueError('Unexpected trailing decoded data or FFmpeg failure')
        except BaseException:
            decoder.kill()
            raise
    result = bounds(samples)
    return dict(boot_tag=capture['boot_tag'],dsi_completions=session['completed'],video_sha256=digest(video),
                video_pts_samples=len(stamps),valid_three_band_samples=len(samples),segments=segments,
                whole_screen_fps_measured=False, matched_application_workload=False, **result)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('video',type=Path)
    parser.add_argument('evidence',type=Path)
    parser.add_argument('--expected-version', type=int, choices=(493, 494), required=True)
    parser.add_argument('--segment',nargs=4,type=int,action='append',required=True,
                        metavar=('X_WHITE','Y_WHITE','X_BLACK','Y_BLACK'))
    args=parser.parse_args()
    if len(args.segment) != BANDS:
        parser.error('Supply the three segments in display top-to-bottom order')
    print(json.dumps(inspect(args.video, args.evidence, args.segment, args.expected_version),indent=2))


if __name__ == '__main__':
    main()
