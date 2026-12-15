#!/usr/bin/env python3
"""Summarize K80 presenter intervals without treating idle FPS as interaction lows."""

import argparse
import json
from pathlib import Path
import re
from statistics import mean, median


def bucket_summary(windows, key):
    grouped = {}
    for window in windows:
        if window.get(key) is None:
            continue
        grouped.setdefault(window[key], []).append(window)
    result = {}
    for bucket, rows in sorted(grouped.items()):
        n = sum(row['intervals'] for row in rows)
        us = sum(row['total_us'] for row in rows)
        long_count = sum(row['over_33333'] for row in rows)
        result[bucket] = dict(windows=len(rows), intervals=n, seconds=round(us / 1e6, 2),
                              fps=round(1e6 * n / us, 2), long_pct=round(100 * long_count / n, 2))
        deltas = [row['nearby_load_us'] for row in rows if row.get('nearby_load_us')]
        if deltas:
            span, top, busy = map(sum, zip(*deltas))
            result[bucket]['nearby_load'] = dict(windows=len(deltas), seconds=round(span / 1e6, 2),
                                                  top_pct=round(100 * top / span, 2),
                                                  busy_pct=round(100 * busy / span, 2))
    return result


def motion_bucket(line):
    # Both axes span 0..32767. Classify by travel per sample, not by FPS.
    match = re.search(r' mv=(\d+)/(\d+)/(\d+)/(\d+)\b', line)
    if not match:
        return None
    x, y, steps, multi = map(int, match.groups())
    if multi or steps < 30:
        return None
    direction = 'x' if x > 2*y else 'y' if y > 2*x else 'mixed'
    travel = (x + y) / (32767 * steps)
    speed = 'still' if travel < .001 else 'slow' if travel < .01 else 'fast'
    return direction + '-' + speed


def vote_summary(votes):
    reset_names = ('single_light', 'backlog', 'wake_or_touch', 'load', 'with_display_wait')
    resets = [v[3] for v in votes if v[3] is not None]
    result = dict(samples=len(votes), median_mhz=median(v[0] for v in votes) if votes else None,
                 bus9=sum(v[1] == 9 for v in votes))
    fixes = [v[4] for v in votes if v[4] is not None]
    if fixes:
        result.update(correction_samples=len(fixes), corrected_ticks=sum(fixes))
    if resets:
        result.update(reset_samples=len(resets), resets=dict(zip(reset_names, map(sum, zip(*resets)))))
    return result


def summarize(text):
    gpu_temps, cpu_peaks, period_gpu = [], [], []
    period_votes, light_votes, display_votes = [], [], []
    totals = se = previous_load = current_load = None
    startup_clips = before_swipe = None
    active = []
    show_us = []
    qseed = []
    touch_modes, drag_touch = [], []
    touch_counts = render_clips = None
    admission = spi = mode = None
    windows = []
    stops = set()
    down_busy = []
    diagnostics = 0
    invalid = 0
    for line in text.splitlines():
        if 'K80 DVFSDBG ' in line and (clips := re.search(r' ec=(\d+)\b', line)):
            render_clips = int(clips[1])
        if 'K80 DVFSDBG ' in line and (clips := re.search(r' sc=(\d+)\b', line)):
            startup_clips = int(clips[1])
        # The logger drains the home row asynchronously. This is a serial
        # boundary, not an exact timestamp for the start of contact.
        if before_swipe is None and 'K80 SWIPE id=0 p=0 rc=0 ' in line:
            before_swipe = dict(samples=len(cpu_peaks), peak_cpu_c=max(cpu_peaks, default=None),
                                peak_gpu_c=max(gpu_temps, default=None), startup_vote_clips=startup_clips,
                                cpu_peak_samples_ge85=sum(t >= 85 for t in cpu_peaks))
        temp = re.search(r'K80 DVFSDBG cT=\d+\.\d+ pT=(\d+\.\d+) gT=(\d+\.\d+) cst=1\b', line)
        if temp and 0 < float(temp[1]) < 150 and 0 < float(temp[2]) < 150:
            # One interval per diagnostic line. Old builds have no counter.
            drop = re.search(r' dropBusy=(\d+)(?=\s|$)', line)
            if drop and int(drop[1]) <= 0xffffffff:
                down_busy.append(int(drop[1]))
            cpu_peaks.append(float(temp[1]))
            gpu_temps.append(float(temp[2]))
            period_gpu.append(float(temp[2]))
            vote = re.search(r' gst=1 g=(\d+)/\d+ b=(\d+) busy=(\d+) xo=[12]\b', line)
            if vote:
                reset = re.search(r' idleReset=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)\b', line)
                corrected = re.search(r' qfix=(\d+)\b', line)
                period_votes.append((*map(int, vote.groups()), tuple(map(int, reset.groups())) if reset else None,
                                     int(corrected[1]) if corrected else None))
        load = re.search(r' load=\d+/(\d+)/(\d+)/(\d+)\b', line)
        if temp and load:
            observed, top, busy = map(int, load.groups())
            if 0 < observed and max(top, busy) <= observed:
                current_load = (observed, top, busy)
                totals = dict(observed_s=round(observed / 1e6, 2), top_pct=round(100 * top / observed, 2),
                              busy_pct=round(100 * busy / observed, 2))
        stop = re.search(r'K80 GPUERR stop=(\d+)/([0-9a-f]+)/([0-9]+)\b', line)
        if stop:
            diagnostics += 1
            if int(stop[1]):
                stops.add(stop[0].split('=')[1])
        fps = re.search(r'K80 FPSDBG fps=(\d+\.\d+) df=\d+ dt=(\d+)', line)
        if not fps:
            continue
        # DVFS and presentation records alternate. Difference the last
        # available counters before consecutive FPS records, including
        # idle boundaries. Never bridge missing records or counter resets.
        nearby = None
        if previous_load and current_load:
            span, high, work = (a - b for a, b in zip(current_load, previous_load))
            if 0 < span <= 9000000 and 0 <= high <= span and 0 <= work <= span:
                nearby = (span, high, work)
        previous_load, current_load = current_load, None
        gpu_c = median(period_gpu) if period_gpu else None
        period_gpu.clear()
        # Sampled votes, not residency. Exclude startup, QSEED fallback,
        # and intervals that include a large busy peak.
        if 8 <= float(fps[1]) <= 12 and ' qs=7 ' in line:
            light_votes.extend(v for v in period_votes if v[2] < 5)
            # Keep high-peak ticks too: changing clocks can change the peak
            # itself. Reject partial display windows and long startup pauses.
            if 5700 <= int(fps[2]) <= 6300:
                display_votes.extend(period_votes)
        period_votes.clear()
        if obs := re.search(r' se=([0-9a-f]+/[0-9a-f]+/[0-9a-f]+)\b', line):
            se = obs[1]
        if float(fps[1]) >= 45:
            active.append(float(fps[1]))
            if show := re.search(r' show=(\d+)\b', line):
                show_us.append(int(show[1]))
        if state := re.search(r' qs=(\d+)\b', line):
            if not qseed or qseed[-1] != int(state[1]):
                qseed.append(int(state[1]))
        if qa := re.search(r' qa=(\d+)/(\d+)\b', line):
            admission = dict(attempt=int(qa[1]), first_failure=int(qa[2]) or None)
            if qc := re.search(r' qc=([0-9a-f]+)\b', line):
                mask = int(qc[1], 16)
                reasons = ('snapshot', 'producer', 'ledger', 'surface', 'copy_count',
                           'dimensions', 'first_fence', 'older_copy', 'unclassified', 'early_copy_retry')
                admission.update(copy_mask=mask, copy_rejections=[name for i, name in enumerate(reasons)
                                                                  if mask & (1 << i)])
                present_reasons = ('unreadable', 'stopped', 'deferred', 'incomplete', 'terminal',
                                   'stop_uncertain_entry', 'stop_live_target', 'stop_dpu', 'stop_seed_back',
                                   'lease_pending', 'writer_unavailable', 'surface_acquire',
                                   'ledger_unreadable', 'no_surface', 'writer_lock_busy',
                                   'writer_yield')
                present = [name for i, name in enumerate(present_reasons, start=10)
                           if mask & (1 << i)]
                if present:
                    admission['present_diagnostics'] = present
        if touch := re.search(r' tch=\d+/\d+/\d+/m(\d+)\(', line):
            mode = int(touch[1])
            if not touch_modes or touch_modes[-1] != mode:
                touch_modes.append(mode)
        transfer = re.search(r' tch=(\d+)/(\d+)/(\d+)/m\d+\([0-9a-f]+\)/iq[0-9a-f]+:(\d+)/(\d+)\b', line)
        if transfer:
            hz, us, retries, gpio, spi_count = map(int, transfer.groups())
            touch_counts = dict(retries=retries, gpio=gpio, spi=spi_count)
        if diag := re.search(r' si=([0-9a-f]+)/(\d+)/(\d+)\b', line):
            spi = dict(attach_hex=diag[1], missed=int(diag[2]), probes=int(diag[3]))
        if ' drag=' not in line:
            continue
        drag = re.search(r' drag=(\d+(?:/\d+){7})\s*$', line)
        if not drag:
            invalid += 1
            continue
        count, elapsed, tail, slow, peak, over16, over33, lost = map(int, drag[1].split('/'))
        if (lost or count > 1024 or tail != (count + 99) // 100 or
                not count >= over16 >= over33 or not elapsed >= slow >= peak or
                slow > tail * peak or elapsed > count * peak or elapsed < count):
            invalid += 1
            continue
        if not count:
            continue
        # Before r305, tch Hz used presentation dt. Keep only nominal six
        # second samples on old builds, independent of drag interval validity.
        wall = re.search(r' tw=(\d+)\b', line)
        reliable_hz = int(wall[1]) > 0 if wall else 5700 <= int(fps[2]) <= 6300
        if transfer and reliable_hz and hz and us and elapsed >= 1000000 and ' qs=7 ' in line:
            drag_touch.append((hz, us))
        # Submission density is a coarse workload proxy. Do not group sparse
        # gestures with sustained drags or mix display fallback with QSEED.
        context = None
        df = int(re.search(r' df=(\d+)', fps[0])[1])
        sub = re.search(r' sub=(\d+)/', line)
        if sub and df and gpu_c is not None and ' qs=7 ' in line and elapsed >= 1000000:
            density = int(sub[1]) / df
            work = 'light' if density < 1.25 else 'medium' if density < 2 else 'heavy'
            thermal = 'lt65' if gpu_c < 65 else '65-75' if gpu_c < 75 else 'ge75'
            context = work + '-' + thermal
        motion = motion_bucket(line)
        windows.append(dict(context=context, gpu_c=gpu_c, motion=motion, nearby_load_us=nearby,
                            matched=context + '/' + motion if context and motion else None,
                            intervals=count, total_us=elapsed, fps=round(1e6 * count / elapsed, 2),
                            low_1pct_fps=round(1e6 * tail / slow, 2) if count >= 100 else None,
                            max_us=peak, over_16667=over16, over_33333=over33))
    count = sum(window['intervals'] for window in windows)
    elapsed = sum(window['total_us'] for window in windows)
    lows = [window['low_1pct_fps'] for window in windows if window['low_1pct_fps'] is not None]
    return dict(gpuerr_samples=diagnostics, distinct_ring_stops=sorted(stops),
                deferred_downvotes=(dict(samples=len(down_busy), attempts=sum(down_busy),
                                         complete=len(down_busy) == len(cpu_peaks)) if down_busy else None),
                peak_cpu_c=max(cpu_peaks, default=None), peak_gpu_c=max(gpu_temps, default=None),
                thermal_samples=len(gpu_temps), gpu_samples_ge75=sum(t >= 75 for t in gpu_temps),
                little_vote_clips=render_clips, startup_vote_clips=startup_clips, before_home_row=before_swipe,
                cpu_peak_samples_ge85=sum(t >= 85 for t in cpu_peaks),
                light_display_votes=vote_summary(light_votes), display_10hz_votes=vote_summary(display_votes),
                gpu_load=totals, spi_readback=se, by_work_temp=bucket_summary(windows, 'context'),
                by_work_temp_motion=bucket_summary(windows, 'matched'),
                qseed_states=qseed, qseed_admission=admission, last_touch_mode=mode, spi_wake=spi,
                touch_modes=touch_modes, last_touch_counters=touch_counts,
                drag_touch=dict(windows=len(drag_touch), median_hz=median(v[0] for v in drag_touch),
                                median_transfer_us=median(v[1] for v in drag_touch)) if drag_touch else None,
                active_show_median_us=median(show_us) if show_us else None,
                drag_over_33333=sum(window['over_33333'] for window in windows) if count else None,
                profile_lines=text.count('K80NM prof '),
                active_windows_ge45=len(active), active_window_mean=round(mean(active), 2) if active else None,
                peak_window_fps=max(active, default=None), invalid_or_lost_drag_windows=invalid,
                drag_intervals=count, drag_fps=round(1e6 * count / elapsed, 2) if elapsed else None,
                median_window_low_1pct_fps=median(lows) if lows else None, drag_windows=windows)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', nargs='+', type=Path)
    args = parser.parse_args()
    print(json.dumps({str(path): summarize(path.read_text(errors='replace')) for path in args.logs}, indent=2))
