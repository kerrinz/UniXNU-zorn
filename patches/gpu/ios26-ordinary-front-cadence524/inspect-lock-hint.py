"""Relate camera observations of the lock hint to verified K80 presenter waits."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import statistics
import subprocess

ROOT = Path(__file__).resolve().parents[1]
OPTICAL = runpy.run_path(ROOT / 'ios26-discard-replaced-overlay496/inspect-marker-quorum.py')
SEGMENTS = [[246, 571, 242, 244], [629, 573, 619, 246], [981, 556, 973, 262]]


def upper_luma(img, left, right):
    # Portrait hint and the separate white home indicator in the 1280x720 host view.
    pixels = sorted(img[y*1280+x] for x in range(left, right, 2) for y in range(350, 467, 2))
    return pixels[len(pixels)*9//10]


def mixed_cutover(last_on, mixed, first_off, ids, last_id):
    if len(mixed) != 1 or ids is None:
        return False
    stamp, contrasts = mixed[0]
    valid = [value for value in ids if value is not None]
    return (bool(valid) and all(value == last_id for value in valid)
            and 0 < stamp - last_on <= .060 and 0 < first_off - stamp <= .060
            and min(contrasts) < 20 and max(contrasts) >= 36)


def inspect(evidence, *, include_samples=False, allow_mixed_cutover=False):
    record = json.loads(evidence.read_text())
    camera = record.get('handoff_camera') or record['camera']['video']
    video = Path(camera.get('video') or camera['path'])
    with video.open('rb') as stream:
        if hashlib.file_digest(stream, 'sha256').hexdigest() != camera['sha256']:
            raise ValueError('Camera digest differs')
    tag = int.from_bytes(bytes.fromhex(record['boot_tag'])[:3], 'little') & 0x3ffff
    overlay = record['long_owner']['overlay']
    last_id = overlay['marked_completions']
    probe = json.loads(subprocess.check_output(['ffprobe','-v','error','-select_streams','v:0',
        '-show_entries','stream=width,height:frame=pts_time','-of','json',video],timeout=30))
    track, = probe['streams']
    times = [float(row['pts_time']) for row in probe['frames']]
    if (track['width'], track['height']) != (1280, 720) or not 2 <= len(times) <= 8000 or any(
            b <= a for a,b in zip(times,times[1:])):
        raise ValueError('Geometry or PTS differs')
    centers = OPTICAL['shared']['band_centers'](SEGMENTS, 1280, 720)
    anchor = None
    samples = []
    last_match = None
    transitions = []
    previous_on = None
    mixed = []
    last_ids = None
    last_bright = None
    with subprocess.Popen(['ffmpeg','-v','error','-nostdin','-i',video,'-pix_fmt','gray',
            '-fps_mode','passthrough','-enc_time_base','1:1000000','-f','rawvideo','-'],
            stdout=subprocess.PIPE) as decoder:
        try:
            for t in times:
                frame = decoder.stdout.read(1280*720)
                if len(frame) != 1280*720:
                    raise ValueError('Truncated optical frame')
                def cell(x,y):
                    return statistics.median(frame[(y+j)*1280+x+i] for j in (-1,0,1) for i in (-1,0,1))
                contrasts = [cell(*b[0])-cell(*b[-1]) for b in centers]
                if min(contrasts) >= 36:
                    ids = [OPTICAL['strip_id'](frame,1280,b,i,tag) for i,b in enumerate(centers)]
                    if ids[0] is not None and len(set(ids)) == 1 and 0 <= last_id - ids[0] <= 16:
                        last_match = (t, ids[0])
                    previous_on = last_bright = t
                    last_ids = ids
                    mixed.clear()
                elif max(contrasts) < 20 and previous_on is not None:
                    if (last_match is not None and 0 <= previous_on - last_match[0] <= .500
                            and (t - previous_on <= .060 or (allow_mixed_cutover and
                                 mixed_cutover(previous_on, mixed, t, last_ids, last_id)))):
                        transitions.append((previous_on,t,last_match))
                    previous_on = None
                elif previous_on is not None and len(mixed) < 2:
                    mixed.append((t, contrasts))
                samples.append((t,upper_luma(frame,996,1014),upper_luma(frame,1027,1044)))
            if decoder.stdout.read(1) or decoder.wait(timeout=10):
                raise ValueError('Unexpected frame count or FFmpeg failure')
        except BaseException:
            decoder.kill()
            raise
    # An edge is usable only when the calibrated markers stay off through
    # the end of the clip. Multiple qualifying edges are ambiguous.
    if previous_on is None and len(transitions) == 1 and last_bright == transitions[0][0] and times[-1]-transitions[0][1] >= 1:
        anchor = list(transitions[0][:2])
    result = dict(boot_tag=record['boot_tag'], video_sha256=camera['sha256'], segments=SEGMENTS,
        marked_id=last_id, cutover_pts_bracket_s=anchor, observed_gaps=[],
        last_confirmed_marker=last_match, whole_screen_fps_measured=False)
    if include_samples:
        result["camera_samples"] = samples
    if anchor is None:
        return result
    for gap in (record.get('presenter_gaps') or {}).get('intervals', []):
        # Approximate host PTS by a single optical anchor. Avoid edge frames.
        clean = overlay['first_clean_completion_us']
        begin = anchor[1] + (gap['previous_done_us']-clean)/1e6 + 0.10
        end = anchor[0] + (gap['next_done_us']-clean)/1e6 - 0.10
        if begin < times[0] or end > times[-1] or begin >= end:
            continue
        window = [(hint,bar) for t,hint,bar in samples if begin <= t <= end]
        if not window:
            continue
        result['observed_gaps'].append(dict(previous_done_us=gap['previous_done_us'],
            next_done_us=gap['next_done_us'], camera_pts_s=[begin,end], pts_count=len(window),
            hint_luma_p90_range=[min(x for x,_ in window),max(x for x,_ in window)],
            home_indicator_luma_p90_range=[min(y for _,y in window),max(y for _,y in window)]))
    pair = record.get('native_cadence_pair')
    if pair:
        result['ordinary_windows'] = {}
        for mode in ('inherited','two_te'):
            window = pair[mode]
            first = anchor[1] + (window['start_us']-overlay['first_clean_completion_us'])/1e6 + .10
            last = anchor[0] + (window['stop_us']-overlay['first_clean_completion_us'])/1e6 - .10
            if first < times[0] or last > times[-1] or first >= last:
                continue
            result['ordinary_windows'][mode] = [dict(pts_s=t,hint_luma_p90=x,indicator_luma_p90=y)
                                                for t,x,y in samples if first <= t <= last]
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('evidence', type=Path)
    print(json.dumps(inspect(parser.parse_args().evidence),indent=2))
