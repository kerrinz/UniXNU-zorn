#!/usr/bin/env python3
"""Host regression cases for K80 gesture grouping and DVFS counters."""
from pathlib import Path
import runpy

analyze = runpy.run_path(str(Path(__file__).resolve().parents[3] / 'scripts/analyze-zorn-gpu-drag.py'))
summarize = analyze['summarize']
motion = analyze['motion_bucket']
assert motion(' mv=70000/100/100/0') == 'x-fast'
assert motion(' mv=55/6000/100/0') == 'y-slow'
assert motion(' mv=70000/100/100/2') is None
assert motion(' mv=80000/100/25/0') is None
assert motion('') is None
sample = """K80 DVFSDBG cT=75.0 pT=80.0 gT=73.2 cst=1 load=400/1000000/100000/400000
K80 FPSDBG fps=50.0 df=300 dt=6000 qs=7 sub=450/41 se=100/100/4fa00000 mv=55/6000/100/0 drag=100/2000000/1/60000/60000/22/4/0
"""
r = summarize(sample * 2)
assert r['gpu_load'] == dict(observed_s=1, top_pct=10, busy_pct=40)
assert r['peak_cpu_c'] == 80 and r['peak_gpu_c'] == 73.2
assert r['little_vote_clips'] is None
assert summarize(sample.replace(' load=', ' ec=125 load='))['little_vote_clips'] == 125
assert r['by_work_temp_motion']['medium-65-75/y-slow'] == dict(
    windows=2, intervals=200, seconds=4, fps=50, long_pct=4)
for text in [sample.replace('qs=7', 'qs=28'), sample.splitlines()[1],
             sample.replace('6000/100/0', '6000/100/1'), sample.replace('22/4/0', '22/4/1')]:
    assert not summarize(text)['by_work_temp_motion']
second = sample.replace('1000000/100000/400000', '7000000/3100000/2500000')
assert summarize(sample + second)['by_work_temp_motion']['medium-65-75/y-slow']['nearby_load'] == dict(
    windows=1, seconds=6, top_pct=50, busy_pct=35)
assert summarize(second + sample)['drag_windows'][1]['nearby_load_us'] is None
assert summarize(sample + sample.splitlines()[1] + '\n' + second)['drag_windows'][2]['nearby_load_us'] is None
light = sample.replace('50.0 df=300', '10.0 df=60').replace(' load=', ' gst=1 g=231/903 b=1 busy=2 xo=1 load=')
assert summarize(light)['light_display_votes'] == dict(samples=1, median_mhz=231, bus9=0)
assert summarize(light.replace('busy=2', 'busy=80'))['light_display_votes']['samples'] == 0
assert summarize(light.replace('qs=7', 'qs=28'))['light_display_votes']['samples'] == 0
assert summarize(light.replace('xo=1', 'xo=0'))['light_display_votes']['samples'] == 0
touch = sample.replace(' mv=', ' tch=135/1315/0/m2(c)/iq1:12652/11880 mv=')
result = summarize(touch * 2 + touch.replace('m2(c)', 'm1(c)').replace('135/1315/0', '133/1360/3'))
assert result['touch_modes'] == [2, 1]
assert result['last_touch_counters'] == dict(retries=3, gpio=12652, spi=11880)
assert result['drag_touch'] == dict(windows=3, median_hz=135, median_transfer_us=1315)
assert summarize(touch.replace('qs=7', 'qs=28'))['drag_touch'] is None
short = touch.replace('dt=6000', 'dt=2400')
assert summarize(short)['drag_touch'] is None and summarize(short)['drag_intervals'] == 100
assert summarize(short.replace(' tch=', ' tw=6000000 tch='))['drag_touch']['median_hz'] == 135
assert summarize(sample)['last_touch_counters'] is None
idle = light.replace(' load=', ' idleReset=12/2/3/4/13 load=')
stats = summarize(idle + light + idle.replace('busy=2', 'busy=80'))['light_display_votes']
assert stats['samples'] == 2 and stats['reset_samples'] == 1
assert stats['resets'] == dict(single_light=12, backlog=2, wake_or_touch=3, load=4, with_display_wait=13)
fixed = idle.replace(' idleReset=', ' qfix=117 idleReset=')
stats = summarize(fixed + idle + fixed.replace('qs=7', 'qs=28'))['light_display_votes']
assert stats['corrected_ticks'] == 117 and stats['correction_samples'] == 1
all_ticks = fixed + fixed.replace('busy=2', 'busy=80') + fixed.replace('dt=6000', 'dt=11111')
result = summarize(all_ticks)
assert result['display_10hz_votes']['samples'] == 2
assert result['display_10hz_votes']['corrected_ticks'] == 234
assert summarize(fixed.replace('dt=6000', 'dt=11111'))['display_10hz_votes']['samples'] == 0
print('PASS motion, temperature, touch, light display and submission groups')

assert r['before_home_row'] is None and r['startup_vote_clips'] is None
hot = sample.replace('pT=80.0', 'pT=90.0').replace(' load=', ' sc=31 load=')
later = hot.replace('pT=90.0', 'pT=91.0').replace(' sc=31', ' sc=44')
run = summarize(sample + hot + 'K80 SWIPE id=0 p=0 rc=0 at=123\n' + later)
assert run['before_home_row'] == dict(samples=2, peak_cpu_c=90, peak_gpu_c=73.2,
                                      startup_vote_clips=31, cpu_peak_samples_ge85=1)
assert run['startup_vote_clips'] == 44 and run['peak_cpu_c'] == 91
assert summarize(hot + 'K80 SWIPE id=0 p=0 rc=3 at=123\n')['before_home_row'] is None
print('PASS startup clips and temperatures before the home row')

qa = light.replace(' qs=7 ', ' qs=7 qa=2/32 ')
assert summarize(qa)['qseed_admission'] == dict(attempt=2, first_failure=32)
qc = qa.replace(' qa=2/32 ', ' qa=2/32 qc=44 ')
assert summarize(qc)['qseed_admission'] == dict(attempt=2, first_failure=32, copy_mask=68,
                                               copy_rejections=['ledger', 'first_fence'])
assert not summarize(qc.replace('qc=44', 'qc=0'))['qseed_admission']['copy_rejections']
print('PASS QSEED copy diagnostics and legacy logs')

assert summarize(qc.replace('qc=44', 'qc=240'))['qseed_admission']['copy_rejections'] == ['first_fence', 'early_copy_retry']
present = summarize(qc.replace('qc=44', 'qc=2409'))['qseed_admission']
assert present['copy_rejections'] == ['snapshot', 'surface']
assert present['present_diagnostics'] == ['unreadable', 'incomplete']
causes = summarize(qc.replace('qc=44', 'qc=f80000'))['qseed_admission']
assert causes['present_diagnostics'] == ['lease_pending', 'writer_unavailable', 'surface_acquire',
                                         'ledger_unreadable', 'no_surface']
writer = summarize(qc.replace('qc=44', 'qc=3000000'))['qseed_admission']
assert writer['present_diagnostics'] == ['writer_lock_busy', 'writer_yield']

drop = sample.replace(' load=', ' dropBusy=3 load=')
assert summarize(sample)['deferred_downvotes'] is None
assert summarize(drop + drop.replace('dropBusy=3', 'dropBusy=0'))['deferred_downvotes'] == dict(
    samples=2, attempts=3, complete=True)
for missing in ('', 'dropBusy=-1', 'dropBusy=3/2', 'dropBusy=4294967296'):
    assert summarize(drop + drop.replace('dropBusy=3', missing))['deferred_downvotes'] == dict(
        samples=1, attempts=3, complete=False)
print('PASS busy downvote intervals, partial coverage and legacy rows')
