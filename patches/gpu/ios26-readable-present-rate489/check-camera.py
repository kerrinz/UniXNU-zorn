#!/usr/bin/env python3
"""Cross-check camera-read DSI/RGB digits against the exact trial's serial bins."""
import argparse
from fractions import Fraction
import json
from pathlib import Path
import runpy
import statistics
import subprocess

OPTICAL = Path(__file__).resolve().parents[1]/'ios26-optical-paired-writes487'/'inspect-optical.py'
REFERENCE = runpy.run_path(str(OPTICAL))
GLYPHS = [
    '111101101101111', '010110010010111', '111001111100111', '111001111001111',
    '101101111001001', '111100111001111', '111100111101111', '111001010010010',
    '111101111101111', '111101111001111', '001001010100100', '000000111000000',
]
DIGITS = dict(zip(GLYPHS, '0123456789/-', strict=True))


def glyph_centers(quad, width, height):
    a, b, c, d = (quad[i:i+2] for i in range(0, 8, 2))
    centers = []
    for glyph in range(7):
        pixels = []
        for row in range(5):
            v = (row + 0.5) / 5
            for col in range(3):
                u = (glyph * 4 + col + 0.5) / 28
                x, y = [round((1-v)*((1-u)*a[i]+u*b[i])+v*((1-u)*d[i]+u*c[i])) for i in range(2)]
                if not (1 <= x < width-1 and 1 <= y < height-1):
                    raise ValueError('HUD sample spans pixels outside video')
                pixels.append([((y+dy)*width+x+dx) for dx in (-1,0,1) for dy in (-1,0,1)])
        centers.append(pixels)
    return centers


def decode_hud(frame, centers):
    luma = [[statistics.median(frame[index] for index in group) for group in glyph] for glyph in centers]
    ordered = sorted(v for glyph in luma for v in glyph)
    dark, light = ordered[len(ordered)//8], ordered[-len(ordered)//8]
    if light-dark < 48:
        return None
    midpoint = (light+dark)/2
    if any(abs(value-midpoint) < (light-dark)/10 for glyph in luma for value in glyph):
        return None
    chars = [DIGITS.get(''.join('1' if v > midpoint else '0' for v in glyph), '?') for glyph in luma]
    text = ''.join(chars)
    if text[3] != '/' or not (text[:3].isdigit() and text[4:].isdigit()):
        return None
    return text


def expected_rates(bins):
    expected = {}
    completed = 0
    for i, row in enumerate(bins):
        count = row['completed_DSI']
        if row['second'] != i or not 0 <= row['sampled_RGB_changes'] <= count <= 255:
            raise ValueError('Serial bins are invalid')
        if i and bins[i-1]['duration_us'] == 1000000:
            prior = bins[i-1]
            text = f"{prior['completed_DSI']:03d}/{prior['sampled_RGB_changes']:03d}"
            # Only the first transfer in a bin can have been drawn before
            # the boundary. Later draws follow a completion in this bin.
            for frame_id in range(completed+2, completed+count+1):
                expected[frame_id] = (i-1,text)
        completed += count
    return expected, completed


def inspect(video, evidence, segments, quad):
    record = json.loads(evidence.read_text())
    if record['version'] != 489 or record['camera']['video']['sha256'] != REFERENCE['digest'](video):
        raise ValueError('Expected exact v489 camera archive')
    tag = int.from_bytes(bytes.fromhex(record['boot_tag'])[:3],'little') & ((1<<18)-1)
    bins = record['confirmed_DSI_and_RGB_changes_by_second']['bins']
    expected, total = expected_rates(bins)
    if total != record['completed_transfer_timing']['session']['completed']:
        raise ValueError('Serial bins disagree with completed transfers')
    info = json.loads(subprocess.check_output([
        'ffprobe','-v','error','-select_streams','v:0','-show_entries',
        'stream=width,height,time_base:frame=pts','-show_frames','-show_streams','-of','json',str(video)],timeout=30))
    track, = info['streams']
    width,height = track['width'],track['height']
    stamps = [int(r['pts'])*Fraction(track['time_base']) for r in info['frames']]
    if not (2 <= len(stamps) <= 8000 and 1 <= width <= 1280 and 1 <= height <= 720
            and all(a < b for a,b in zip(stamps,stamps[1:]))):
        raise ValueError('Unexpected camera timing or size')
    centers = REFERENCE['band_centers'](segments,width,height)
    glyphs = glyph_centers(quad,width,height)
    markers, matches, differences = [], {}, {}
    command = ['ffmpeg','-v','error','-nostdin','-noautorotate','-i',str(video),'-an',
               '-f','rawvideo','-pix_fmt','gray','-fps_mode','passthrough','-enc_time_base','1:1000000','-']
    with subprocess.Popen(command,stdout=subprocess.PIPE) as decoder:
        try:
            for stamp in stamps:
                data = decoder.stdout.read(width*height)
                if len(data) != width*height:
                    raise ValueError('Decoded frames differ from archived PTS')
                frame = REFERENCE['decode'](data,width,centers,tag)
                if frame is None:
                    continue
                if frame > total:
                    raise ValueError('Optical marker exceeds serial completion count')
                markers.append((stamp,frame))
                if frame not in expected or (observed := decode_hud(data,glyphs)) is None:
                    continue
                second, text = expected[frame]
                row = dict(pts_seconds=float(stamp),frame_id=frame,second=second,read=observed,expected=text)
                (matches if observed == text else differences)[frame] = row
            if decoder.stdout.read(1) or decoder.wait(timeout=10):
                raise ValueError('Unexpected trailing decoded data or FFmpeg failure')
        except BaseException:
            decoder.kill()
            raise
    covered = sorted({row['second'] for row in matches.values()})
    return dict(boot_tag=record['boot_tag'], video_sha256=record['camera']['video']['sha256'],
                segments=segments, hud_quadrilateral=quad, valid_optical_samples=len(markers),
                marker_bounds=REFERENCE['bounds'](markers),
                qualified_hud=len(covered)>=3 and not differences, matched_seconds=covered,
                matched_frames=list(matches.values()), mismatched_frames=list(differences.values()))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('video',type=Path)
    parser.add_argument('evidence',type=Path)
    parser.add_argument('--segment',nargs=4,type=int,action='append',required=True)
    parser.add_argument('--hud',nargs=8,type=int,required=True,help='Camera quadrilateral, from HUD top-left clockwise')
    args = parser.parse_args()
    if len(args.segment) != 3:
        parser.error('Need three optical bands in display order')
    print(json.dumps(inspect(args.video,args.evidence,args.segment,args.hud),indent=2))


if __name__ == '__main__':
    main()
