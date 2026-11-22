"""Compare observable lock-hint intensity steps during and after native cadence ownership."""
import argparse
import json
from pathlib import Path
import runpy

optics = runpy.run_path(Path(__file__).resolve().parents[1] /
                        'ios26-ordinary-front-cadence524/inspect-lock-hint.py')


def fades(samples):
    # Start from three consecutive dark camera frames and require two bright
    # frames to finish. A stable intermediate band needs adjacent exposures.
    dark = 0
    bright = 0
    armed = False
    rising = []
    result = []
    previous = None
    for t, hint, bar in samples:
        discontinuity = previous is not None and t - previous > .060
        previous = t
        if bar < 220 or discontinuity:
            armed = False
            dark = bright = 0
            rising.clear()
        if bar < 220:
            continue
        if hint <= 24:
            dark += 1
            if dark >= 3:
                armed = True
            rising.clear()
            bright = 0
            continue
        dark = 0
        if not armed:
            continue
        rising.append((t,hint,bar))
        bright = bright+1 if hint >= 216 else 0
        if bright < 2:
            continue
        stable = {x//16 for (_,x,_),(_,y,_) in zip(rising,rising[1:])
                  if 32 <= x < 208 and x//16 == y//16}
        bars = [b for _,_,b in rising]
        if max(bars)-min(bars) <= 15:
            result.append(dict(begin_pts_s=rising[0][0],end_pts_s=t,
                               consecutive_intermediate_bands=sorted(stable),
                               indicator_range=[min(bars),max(bars)]))
        armed = False
        rising.clear()
        bright = 0
    return result


def inspect(path):
    record = json.loads(path.read_text())
    report = optics['inspect'](path, include_samples=True, allow_mixed_cutover=True)
    samples = report.pop('camera_samples')
    anchor = report['cutover_pts_bracket_s']
    pair = record.get('native_cadence_pair')
    if not anchor or not pair or not record.get('post_refresh_copies'):
        return report
    # Use equal-length segments and trim both edges to absorb timestamp and
    # exposure uncertainty. The second interval starts after the restored
    # configuration was checked; the register is not read throughout it.
    clean = record['long_owner']['overlay']['first_clean_completion_us']
    mode = pair['two_te']
    fast_start = anchor[1] + (mode['start_us']-clean)/1e6 + .15
    fast_stop = anchor[0] + (mode['stop_us']-clean)/1e6 - .15
    post_start = anchor[1] + (record['post_refresh_copies']['stop_us']-clean)/1e6 + .15
    length = min(fast_stop-fast_start, samples[-1][0]-post_start)
    report.pop('ordinary_windows',None)
    if length < 4:
        return report
    segments = [(t,x,y) for t,x,y in samples if
                fast_start <= t < fast_start+length or post_start <= t < post_start+length]
    # The camera black level includes ambient light reflected by the panel.
    # Use one shared calibration for both intervals; keep the indicator in
    # original camera units so changes in exposure still invalidate a pulse.
    levels = sorted(x for _,x,_ in segments)
    black = levels[len(levels)//10]
    white = sorted(y for _,_,y in segments)[len(levels)//2]
    report['shared_luma_reference'] = dict(hint_p10=black, indicator_median=white)
    if white - black < 128:
        return report
    result = {}
    for name,start in [('two_te',fast_start),('after_restore',post_start)]:
        rows = [(t,x,y) for t,x,y in samples if start <= t < start+length]
        pulses = fades([(t, round(255*(x-black)/(white-black)), y) for t,x,y in rows])
        result[name] = dict(pts_range=[start,start+length],camera_frames=len(rows),
                            complete_rises=pulses)
    report['lock_hint_fades'] = result
    return report


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('device_record', type=Path)
    print(json.dumps(inspect(parser.parse_args().device_record),indent=2))
