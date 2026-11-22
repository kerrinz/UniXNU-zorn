#!/usr/bin/env python3
"""Compare complete three-band ScreenProbe samples in paired optical clips."""

import argparse
from collections import Counter
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
TAG_TOOLS = HERE.parent/'patches/gpu/ios26-screen-probe-run-tag3/inspect-run.py'
ROLES = ('K80_arm64e', 'reference_arm64')
SETTLE_SECONDS = 1
SAMPLE_SECONDS = 8


def video_source(video, rect, side, capture_timestamps=False, rotation=0):
    if video.is_symlink() or not video.is_file() or not 0 < video.stat().st_size <= 512 * 1024**2:
        raise ValueError('Expected a regular optical clip no larger than 512 MiB')
    video = video.resolve()
    probe = ['ffprobe', '-v', 'error', '-protocol_whitelist', 'file,pipe', '-select_streams', 'v:0',
             '-show_frames', '-show_streams', '-show_entries', 'stream=width,height,time_base:frame=pts',
             '-of', 'json', str(video)]
    data = json.loads(subprocess.check_output(probe, timeout=45))
    track, = data['streams']
    x, y, width, height = rect
    if not (0 <= x < x+width <= track['width'] <= 8192 and
            0 <= y < y+height <= track['height'] <= 8192 and width >= 136 and height >= 136):
        raise ValueError('The calibrated rectangle is outside the image or too small for the marker cells')
    unit = Fraction(track['time_base'])
    stamps = [int(frame['pts']) * unit for frame in data['frames']]
    if (not 2 <= len(stamps) <= 16_000 or unit <= 0 or any(a >= b for a, b in zip(stamps, stamps[1:]))):
        raise ValueError('Expected explicit, strictly increasing PTS for 2 to 16000 video samples')
    if not capture_timestamps and stamps[-1] - stamps[0] > 30:
        raise ValueError('Expected at most 30 seconds on the video time base')
    rotations = {0: '', 90: 'transpose=clock,', 180: 'hflip,vflip,', 270: 'transpose=cclock,'}
    if rotation not in rotations:
        raise ValueError('Optical rotation must be a clockwise quarter turn')
    filters = (f'crop={width}:{height}:{x}:{y}:exact=1,{rotations[rotation]}'
               f'scale={side}:{side}:flags=area,format=gray')
    ffmpeg = ['ffmpeg', '-v', 'error', '-nostdin', '-timelimit', '100', '-protocol_whitelist', 'file,pipe',
              '-noautorotate', '-i', str(video), '-map', '0:v:0', '-an', '-vf', filters, '-fps_mode',
              'passthrough', '-f', 'rawvideo', '-pix_fmt', 'gray', '-']
    return video, stamps, ffmpeg


def capture_clock(raw, video_sha256, stamps):
    clock = json.loads(raw)
    if (type(clock['version']) is not int or clock['version'] != 1 or clock['video_sha256'] != video_sha256
            or clock['clock'] != 'independent_monotonic_ns'):
        raise ValueError('Capture clock schema or video digest differs')
    base = clock['video_pts_time_base']
    error = clock['timestamp_uncertainty_ns']
    if (not isinstance(base, list) or len(base) != 2
            or any(type(value) is not int or not 0 < value < (1 << 32) for value in base)
            or type(error) is not int or not 0 <= error < (1 << 63)):
        raise ValueError('Capture clock has an invalid time base or uncertainty')
    pts_unit = Fraction(*base)
    rows = clock['frames']
    if not isinstance(rows, list) or len(rows) != len(stamps):
        raise ValueError('Capture clock does not cover every presented video sample')
    instants = []
    for item, expected in zip(rows, stamps, strict=True):
        if (not isinstance(item, list) or len(item) != 2 or any(type(value) is not int for value in item)
                or not -(1 << 63) <= item[0] < (1 << 63) or item[0] * pts_unit != expected
                or not 0 <= item[1] < (1 << 63)):
            raise ValueError('Capture clock frame does not match the video PTS')
        instants.append(item[1])
    if (any(a >= b for a, b in zip(instants, instants[1:]))
            or not 0 < instants[-1] - instants[0] <= 30 * 10**9):
        raise ValueError('Capture clock must increase across the whole clip')
    return ([Fraction(value - instants[0], 10**9) for value in instants], Fraction(error, 10**9),
            dict(sha256=hashlib.sha256(raw).hexdigest(), timestamp_uncertainty_ns=error,
                 exact_video_digest_and_pts_verified=True, independent_clock_origin_verified=False))

def scan_markers(stream, stamps, codec, tag, submitted):
    measured, bad, counts = [], [], Counter()
    saw_tag = saw_end = False
    frame_bytes = codec['SIDE'] ** 2
    for stamp in stamps:
        gray = stream.read(frame_bytes)
        if len(gray) != frame_bytes:
            raise ValueError('Decoded camera frames ended before their PTS')
        codes = [codec['decode_band'](gray, y) for y in codec['BAND_CENTERS']]
        if None in codes:
            bad.append((stamp, 'unreadable'))
        elif all(2048 <= value < 3072 for value in codes):
            actual = sum((value - 2048) << (10 * index) for index, value in enumerate(codes))
            if actual != tag or measured or saw_end:
                raise ValueError('Unexpected ScreenProbe run tag or warmup order')
            saw_tag = True
            counts['warmup'] += 1
        elif len(set(codes)) != 1:
            bad.append((stamp, 'band_disagreement'))
        elif codes[0] == codec['END']:
            if not measured:
                raise ValueError('End marker preceded the first measured ID')
            saw_end = True
            counts['end'] += 1
        elif 1 <= codes[0] <= 2047:
            if (not saw_tag or saw_end or codes[0] > submitted
                    or (measured and codes[0] < measured[-1][1])):
                raise ValueError('Unexpected measured ID, run boundary, or frame order')
            measured.append((stamp, codes[0]))
        else:
            bad.append((stamp, 'unreadable'))
    if stream.read(1):
        raise ValueError('Decoded camera frames exceed their archived PTS')
    if not saw_tag or not saw_end:
        raise ValueError('The clip lacks its tagged warmup or measured end marker')
    return measured, bad, counts


def bounds(stamps, measured, bad, uncertainty=Fraction(0), coordinate='pts'):
    begin = measured[0][0] + SETTLE_SECONDS
    end = begin + SAMPLE_SECONDS
    # Each sample and the first measured sample can differ from its nominal
    # time. Use their combined uncertainty at both ends of the fixed window.
    guard = 2 * uncertainty
    before = next((point for point in reversed(measured) if point[0] <= begin - guard), None)
    after = next((point for point in measured if point[0] >= end + guard), None)
    within = [(time, code) for time, code in measured if begin + guard <= time <= end - guard]
    if before is None or after is None or len(within) < 2:
        raise ValueError('The tagged capture does not cover the fixed optical window')
    # An increase between two guaranteed in-window samples implies at
    # least one complete visible change.
    lower = sum(a[1] < b[1] for a, b in zip(within, within[1:]))
    # The outer valid samples bound advances under ordered presentation.
    upper = after[1] - before[1]
    samples = [time for time in stamps if begin <= time <= end]
    possibly_inside = sum(begin - guard <= time <= end + guard for time in stamps)
    valid_times = [begin, *(time for time, _ in within), end]
    gaps = [b-a for a, b in zip(stamps, stamps[1:]) if a < end and b > begin]
    issues = Counter(reason for time, reason in bad if begin <= time <= end)
    return {
        f'begin_{coordinate}_s': float(begin),
        f'end_{coordinate}_s': float(end),
        f'first_measured_{coordinate}_s': float(measured[0][0]),
        f'last_measured_{coordinate}_s': float(measured[-1][0]),
        'duration_s': SAMPLE_SECONDS,
        'outer_valid_ids': [before[1], after[1]],
        'outer_sample_gap_before_ms': float((begin-before[0])*1000),
        'outer_sample_gap_after_ms': float((after[0]-end)*1000),
        'in_window_video_samples': len(samples),
        'in_window_matched_samples': len(within),
        'in_window_unreadable': issues['unreadable'],
        'in_window_band_disagreement': issues['band_disagreement'],
        'largest_camera_interval_ms': float(max(gaps)*1000),
        'largest_matched_sample_gap_ms': float(max(b-a for a, b in zip(valid_times, valid_times[1:]))*1000),
        'confirmed_advances': lower,
        'ordered_possible_advances': upper,
        'confirmed_advances_per_s': lower / SAMPLE_SECONDS,
        'ordered_possible_advances_per_s': upper / SAMPLE_SECONDS,
        'max_directly_confirmable_advances_per_s_from_camera_samples': max(0, possibly_inside - 1) / SAMPLE_SECONDS,
    }


def inspect_run(pair, role, args, window, tag_tools, codec, rotation=0):
    log, path, rect, clock_path = args
    build = window['load_build'](pair, role)
    raw = window['read'](log, 2 * 1024**2)
    app, tag = tag_tools['app_run'](window, raw, build)
    if not app['completed_measurement_and_marker']:
        raise ValueError('ScreenProbe application run did not complete and drain')
    path, stamps, command = video_source(path, rect, codec['SIDE'], capture_timestamps=clock_path is not None,
                                         rotation=rotation)
    with path.open('rb') as f:
        video_sha = hashlib.file_digest(f, 'sha256').hexdigest()
    uncertainty, coordinate, clock = Fraction(0), 'pts', None
    if clock_path:
        clock_raw = window['read'](clock_path, 2 * 1024**2)
        stamps, uncertainty, clock = capture_clock(clock_raw, video_sha, stamps)
        coordinate = 'capture'
    with subprocess.Popen(command, stdout=subprocess.PIPE) as child:
        try:
            frames, bad, counts = scan_markers(child.stdout, stamps, codec, int(tag, 16), app['submitted'])
            if child.wait(timeout=15):
                raise ValueError('Optical video decoding failed')
        except (ValueError, OSError, subprocess.TimeoutExpired):
            child.kill()
            child.wait()
            raise
    report = dict(role=role, video_sha256=video_sha, rectangle=rect, rotation_clockwise=rotation, run_tag=tag,
                  log_sha256=hashlib.sha256(raw).hexdigest(), application=app,
                  warmup_and_end_samples=dict(counts),
                  interval=bounds(stamps, frames, bad, uncertainty, coordinate))
    if clock:
        report['capture_clock'] = clock
    if pair.get('frame_timing_version') is not None:
        timing = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-frames.py'))
        summary, times = timing['check'](pair, role, raw)
        begin = frames[0][0] + SETTLE_SECONDS
        report['metal_frame_timing'] = summary
        report['same_frame_optical_and_Metal'] = timing['match_optical'](times, frames, begin + 2 * uncertainty,
                                                                  begin + SAMPLE_SECONDS - 2 * uncertainty)
    return report


def compare(k80, sheng):
    if k80['run_tag'] == sheng['run_tag'] or k80['video_sha256'] == sheng['video_sha256']:
        raise ValueError('K80 and Sheng must have distinct run tags and video archives')
    if ('capture_clock' in k80) != ('capture_clock' in sheng):
        raise ValueError('Supply matching time sources for both optical clips')
    candidate, reference = k80['interval'], sheng['interval']
    lower = candidate['confirmed_advances'] - reference['ordered_possible_advances']
    upper = candidate['ordered_possible_advances'] - reference['confirmed_advances']
    result = 'overlap'
    if lower >= 0:
        result = 'k80_at_least_sheng'
    elif upper < 0:
        result = 'k80_below_sheng'
    return dict(ordered_three_band_result=result, ordered_advance_difference=[lower, upper],
                ordered_advances_per_second_difference=[lower/SAMPLE_SECONDS, upper/SAMPLE_SECONDS],
                time_source='external_capture_clock' if 'capture_clock' in k80 else 'video_pts',
                device_and_boot_identity_verified=False, capture_timebase_calibrated=False,
                whole_panel_fps=None, physical_acceptance_verified=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True, help='ScreenProbe v3 build-pair JSON')
    for name in ('k80', 'sheng'):
        parser.add_argument(f'--{name}-log', type=Path, required=True)
        parser.add_argument(f'--{name}-video', type=Path, required=True)
        parser.add_argument(f'--{name}-rect', type=int, nargs=4, required=True, metavar=('X', 'Y', 'WIDTH', 'HEIGHT'))
        parser.add_argument(f'--{name}-rotate', type=int, choices=(0, 90, 180, 270), default=0,
                            help='Clockwise rotation applied after cropping in stored video coordinates')
        parser.add_argument(f'--{name}-clock', type=Path, help='Independent per-frame capture timestamp archive')
    args = parser.parse_args()
    if (args.k80_clock is None) != (args.sheng_clock is None):
        parser.error('Specify both capture clock archives or use original video PTS for both clips')
    window = runpy.run_path(str(HERE/'inspect-ios26-screen-probe-window.py'))
    tag = runpy.run_path(str(TAG_TOOLS))
    codec = runpy.run_path(str(HERE/'inspect-ios26-screen-probe.py'))
    try:
        pair_raw = window['read'](args.pair, 64 * 1024)
        pair = json.loads(pair_raw)
        window['require'](pair['wire_version'] == 3, 'Expected the ScreenProbe v3 pair')
        k80, sheng = [inspect_run(pair, role, (getattr(args, name+'_log'), getattr(args, name+'_video'),
                                              getattr(args, name+'_rect'), getattr(args, name+'_clock')), window, tag, codec,
                                       rotation=getattr(args, name+'_rotate'))
                      for name, role in zip(('k80', 'sheng'), ROLES, strict=True)]
        result = dict(build_pair_sha256=hashlib.sha256(pair_raw).hexdigest(), K80=k80, Sheng=sheng,
                      comparison=compare(k80, sheng), phone_access=False)
    except (OSError, ValueError, KeyError, TypeError, ZeroDivisionError, subprocess.SubprocessError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
