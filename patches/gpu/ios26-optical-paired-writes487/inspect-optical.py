#!/usr/bin/env python3
"""Extract physical scanout marker bounds from an exact K80 trial video."""
import argparse
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import statistics
import subprocess

CELLS = 21
BANDS = 3


def band_centers(segments, width, height):
    centers = []
    for x0, y0, x1, y1 in segments:
        if max(abs(x1-x0), abs(y1-y0)) < 4*(CELLS-1):
            raise ValueError('Marker cells are too small in the captured image')
        segment = [(round(x0+(x1-x0)*i/(CELLS-1)), round(y0+(y1-y0)*i/(CELLS-1)))
                   for i in range(CELLS)]
        if not all(1 <= x < width-1 and 1 <= y < height-1 for x,y in segment):
            raise ValueError('Marker cells are outside the captured image')
        centers.append(segment)
    return centers


def decode(frame, width, centers, expected_tag):
    frames = []
    for band, cells in enumerate(centers):
        luma = [statistics.median(frame[(y+dy)*width+x+dx] for dy in (-1,0,1) for dx in (-1,0,1))
                for x,y in cells]
        white, black = luma[0], luma[-1]
        if white - black < 36:
            return None
        midpoint = (white + black) / 2
        if any(abs(value-midpoint) < (white-black)/8 for value in luma[1:-1]):
            return None
        data = sum((value > midpoint) << i for i,value in enumerate(luma[1:18]))
        crc = band
        for i in range(17):
            crc = (crc >> 1) ^ (3 if (crc ^ (data >> i)) & 1 else 0)
        observed = sum((value > midpoint) << i for i,value in enumerate(luma[18:20]))
        if crc != observed or (data >> 11) != ((expected_tag >> (6*band)) & 63):
            return None
        frames.append(data & 2047)
    if not frames[0] or len(set(frames)) != 1:
        return None
    return frames[0]


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream,'sha256').hexdigest()


def bounds(samples):
    if len(samples) < 2:
        raise ValueError('Fewer than two readable optical samples')
    if any(a[1] > b[1] for a,b in zip(samples,samples[1:])):
        raise ValueError('Optical frame IDs went backwards')
    first, last = samples[0], samples[-1]
    duration = last[0] - first[0]
    if duration < 8 or last[1] == first[1]:
        raise ValueError('Optical samples do not span at least eight seconds of activity')
    lower = sum(a[1] < b[1] for a,b in zip(samples,samples[1:]))
    upper = last[1] - first[1]
    return dict(begin_pts_s=float(first[0]), end_pts_s=float(last[0]),
                first_observed_id=first[1], last_observed_id=last[1],
                confirmed_advances_lower_bound=lower, possible_advances_upper_bound=upper,
                observed_advances_per_second_lower=float(lower/duration),
                observed_advances_per_second_upper=float(upper/duration))


def inspect(video, evidence, segments):
    capture = json.loads(evidence.read_text())
    session = capture['cdc']['sustained_DSI']
    if session['result'] != 'restored' or not 0 < session['completed'] < 2048:
        raise ValueError('The DSI session did not establish a count and complete recovery')
    if (not video.is_file() or video.is_symlink() or video.stat().st_size > 64*1024**2
            or digest(video) != capture['camera']['video']['sha256']):
        raise ValueError('Video does not match the trial archive')
    identity = bytes.fromhex(capture['boot_tag'])
    if len(identity) != 16 or capture['version'] != 487:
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
               '-f','rawvideo','-pix_fmt','gray','-fps_mode','passthrough','-']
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
    parser.add_argument('--segment',nargs=4,type=int,action='append',required=True,
                        metavar=('X_WHITE','Y_WHITE','X_BLACK','Y_BLACK'))
    args=parser.parse_args()
    if len(args.segment) != BANDS:
        parser.error('Supply the three segments in display top-to-bottom order')
    print(json.dumps(inspect(args.video,args.evidence,args.segment),indent=2))


if __name__ == '__main__':
    main()
