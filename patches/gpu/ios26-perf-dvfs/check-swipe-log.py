#!/usr/bin/env python3
"""Reject mixed runs, invalid releases, stalls and missing serial records."""
from pathlib import Path
import runpy

m = runpy.run_path(str(Path(__file__).resolve().parents[3] / 'scripts/analyze-zorn-swipe-bench.py'))
summarize = m['summarize']
lines = []
for i, p in enumerate(m['PLAN']):
    ms = (480, 960, 960, 1920, 1920)[p]
    n = ms // 160
    lines.append(f'K80 SWIPE id={i} p={p} rc=0 at={5000+i*5000} ms={ms} n={1+ms//8} late=1 '
                 f'raw=0/0 temp=751/721 load=500000/100000/200000 '
                 f'drag={n}/{n*160000}/1/160000/160000/{n}/{n}/0')
text = '\n'.join(lines)
r = summarize(text)
assert r['valid'] and len(r['rows']) == 13
assert r['by_phase']['control']['runs'] == 3
assert r['scored']['runs'] == 12 and r['scored']['intervals'] == 108
assert [g['intervals'] for g in r['by_round']] == [36] * 3
assert r['by_phase']['left']['fps'] == 6.25
assert r['by_phase']['right']['top_pct'] == 40
for bad in ('', text + '\n' + text, '\n'.join(lines[:-1]), text.replace('raw=0/0', 'raw=0/e00002c0'),
            text.replace('p=1', 'p=3'), text.replace('late=1', 'late=70'), text.replace('rc=0', 'rc=3'),
            text.replace('n=121', 'n=21'), text.replace('drag=6/960000', 'drag=6/500000'),
            text.replace('rc=0', 'rc=?'), text.replace('/6/6/0', '/6/6/1')):
    result = summarize(bad)
    assert not result['valid'] and not result['by_phase'] and not result['scored'] and not result['by_round']
print('PASS bounded swipe log validation')

# Two 960 ms legs with a 160 ms interval straddling the reversal.
trial = []
for i, phase in enumerate(m['PLAN']):
    count = 0 if not i else (1 if phase <= 2 else 2)
    row = lines[i].replace('500000/100000/200000', f'{960000*count}/{240000*count}/{120000*count}')
    if count == 2:
        row = row.replace('12/1920000/1/160000/160000/12/12/0', '11/1760000/1/160000/160000/11/11/0')
    trial.append(f'{row} parts={count}')
    for leg in range(count):
        n = 5 if count == 2 else 6
        trial.append(f'K80 SWPART id={i} leg={leg} ms=960 ok=1 drag={n}/{n*160000}/{n}/{n}/160000 '
                     f'load=960000/240000/120000 sub=12/360 cost={n+1}/12/600/120 retry=0/0/6/12/480')
full = '\n'.join(trial)
r = summarize(full)
assert r['valid'], r['errors']
assert len(r['by_part']) == 6 and r['rows'][3]['turn_gap_us'] == 160000
down = r['by_part']['notification_down']
assert down['xo_wall_pct'] == 100 and down['sampled_busy_us_per_copy'] == 40000
assert r['by_phase']['notification']['sampled_busy_us_per_copy'] == 40000
assert r['scored']['sampled_busy_us_per_copy'] == round(18 * 240000 / 114, 2)
assert summarize(text)['scored']['sampled_busy_us_per_copy'] is None
window = m['gpu_window']
good = dict(ms=1000, xo_us=1050000, busy_us=700000, top_us=0)
assert window([good], 100) == dict(xo_wall_pct=105, sampled_busy_us_per_copy=7000)
for bad in (dict(xo_us=699999), dict(xo_us=1100001), dict(busy_us=1050001), dict(top_us=1050001)):
    assert window([good, dict(good, **bad)], 200)['sampled_busy_us_per_copy'] is None
assert window([good], 0)['sampled_busy_us_per_copy'] is None
assert down['submits_per_frame'] == 2 and down['mean_submit_us'] == 30
assert down['per_frame']['fence_us'] == 80 and down['busy_pct'] == 25 and down['runs'] == 3
assert r['by_part']['control_up']['intervals'] == 15
for bad in ('\n'.join(trial[:-1]), full.replace(' leg=1', ' leg=0', 1), full.replace(' ok=1', ' ok=0', 1),
            full.replace(' parts=2', '', 1), full.replace(' parts=1', ' parts=0', 1),
            full.replace('960000/240000', '960000/240001', 1), full.replace('5/800000', '5/500000', 1),
            full.replace('cost=6/', 'cost=0/', 1), full.replace('SWPART id=2', 'SWPART id=1', 1),
            full.replace('11/1760000', '11/1800000', 1), full.replace('retry=', 'missing=', 1)):
    result = summarize(bad)
    assert not result['valid'] and not result['by_phase'] and not result['by_part']
print('PASS swipe leg coverage, turn gap, counter totals and retry costs')

assert down['frame_votes'] is None
voted = full.replace('6/12/480', '6/12/480 fv=7')
r = summarize(voted)
assert r['valid'] and r['by_part']['notification_down']['frame_votes'] == 21
assert not summarize(voted.replace(' fv=7', '', 1))['valid']
assert not summarize(voted.replace(' fv=7', ' fv=-1', 1))['valid']
print('PASS optional per-leg frame votes and version consistency')

assert summarize(text)['scored']['wall_fps'] is None
assert summarize(full)['scored']['wall_fps'] == 6.6
assert summarize(full)['by_phase']['notification']['wall_fps'] == 6.25
scanned = []
for line in trial:
    if 'SWIPE ' in line:
        n = int(line.split(' drag=')[1].split('/')[0])
        line += f' over8={n} scan={n}/{n*160000}/{n*19}/0/0/{n*80000}/0'
    scanned.append(line)
logged = '\n'.join(scanned)
result = summarize(logged)
assert result['valid'] and result['scored']['within_8333_pct'] == 0
assert all(summarize(old)['scored']['interval_bins'] is None for old in (text, full))
assert result['scored']['interval_bins']['gt_33333_us'] == 102
assert result['by_phase']['notification']['interval_bins']['gt_33333_us'] == 33
assert [g['interval_bins']['gt_33333_us'] for g in result['by_round']] == [34] * 3
contacts = [dict(row, intervals=10, over8=9, over16=7, long=4) for row in result['rows'][1:3]]
mixed = m['metrics'](contacts)
assert mixed['interval_bins'] == dict(le_8333_us=2, us_8334_16667=4, us_16668_33333=6, gt_33333_us=8)
assert mixed['within_8333_pct'] == 10 and mixed['long_pct'] == 40
stats = result['scored']['scan']
assert stats['valid'] and stats['interface_hz'] == 118.75 and stats['producer_gap_pct'] == 50
assert not summarize(logged.replace('over8=6 ', 'over8=1 ', 1))['valid']
assert not summarize(logged.replace(' scan=6/', ' scan=0/', 1).replace('/114/0/0/', '/114/1/0/', 1))['valid']
assert not summarize(logged.replace('/480000/0\n', '/480000/1\n', 1))['scored']['scan']['valid']
# Positive counter jumps count once, not once per skipped scan. The
# first copy of each contact is separate even if counters match across it.
assert stats['copy_scan_buckets']['count'] == 114
repeat = summarize(logged.replace('/114/0/0/', '/114/2/0/'))
g = repeat['scored']
assert repeat['valid'] and g['scan']['same'] > 0
count = 114 - g['scan']['same']
assert g['scan']['copy_scan_buckets'] == dict(count=count, per_second=round(1e6*count/g['wall_us'], 2))
r = result['rows'][1]
short = dict(r, scan=dict(r['scan'], pairs=r['scan']['pairs']-1))
assert m['scan_summary']([short])['copy_scan_buckets'] is None
assert m['scan_summary']([dict(r, scan=dict(r['scan'], failures=1))])['copy_scan_buckets'] is None
print('PASS full-window copy rates, scan counter spans and failure isolation')

assert summarize(logged)['lock'] is None
end = '\nK80 SWLOCK at=67400 done=13 rc=0 sent=1 lit=64/0/0 copies5s=0'
locked = summarize(logged + end)
assert locked['valid'] and locked['lock']['dark_and_idle'] and locked['scored'] == result['scored']
assert not summarize(logged + end.replace('copies5s=0', 'copies5s=50'))['lock']['dark_and_idle']
assert not summarize(logged + end.replace('64/0/0', '64/0/1'))['lock']['dark_and_idle']
skipped = summarize(logged + end.replace('sent=1 lit=64/0/0 copies5s=0', 'sent=0 lit=0/-1/-1 copies5s=-1'))
assert skipped['valid'] and not skipped['lock']['dispatched'] and not skipped['lock']['dark_and_idle']
for bad in (end + end, end.replace('64/', '0/'), end.replace('67400', '65000'), end.replace('done=13', 'done=12')):
    assert not summarize(logged + bad)['valid']
print('PASS lock dispatch, timing, dark-grid and idle evidence')

waited = logged.replace('6/12/480', '6/12/480 wait=3/6/2')
r = summarize(waited)
assert r['valid'] and r['by_part']['left']['progress_waits'] == dict(
    no_block=9, other_return=18, timed_out=6, timeout_pct_of_blocks=25, timeouts_per_copy=0.286)
assert summarize(logged)['by_part']['left']['progress_waits'] is None
assert summarize(waited.replace('wait=3/6/2','wait=3/0/0'))['by_part']['right']['progress_waits']['timeout_pct_of_blocks'] is None
for bad in ('', ' wait=0/1', ' wait=0/0/4294967296'):
    assert not summarize(waited.replace(' wait=3/6/2', bad, 1))['valid']
print('PASS observed GPU progress wait outcomes and legacy evidence')

polled = waited.replace('wait=3/6/2', 'wait=3/6/2 poll=1/0/0/1/0/4')
r = summarize(polled)
assert r['valid'] and r['by_part']['left']['progress_waits']['extended'] == 12
assert r['by_part']['left']['progress_waits']['short_retry'] == 3
for bad in ('', ' poll=1/0/0/0/0/4', ' poll=0/0/2/0/0/0', ' poll=1/0/0/1/0/20'):
    assert not summarize(polled.replace(' poll=1/0/0/1/0/4', bad, 1))['valid']
print('PASS next-attempt timeout classification and fallback accounting')

supplied = []
for line in polled.splitlines():
    if ' scan=' in line:
        gap = int(line.split(' scan=')[1].split('/')[5])
        line += f' supply=1/{gap//2}/{gap//4}/0/{gap//4}'
    supplied.append(line)
data = '\n'.join(supplied)
r = summarize(data)
assert r['valid'], r['errors']
assert r['scored']['scan']['supply']['matched'] == 12
assert r['scored']['scan']['supply']['coverage_pct'] == 75
for bad in ('', ' supply=1/0/0/0/480000', ' supply=7/240000/120000/0/120000', ' supply=1/240000/120001/0/120000'):
    assert not summarize(data.replace(' supply=1/240000/120000/0/120000', bad, 1))['valid']
print('PASS submit timing coverage and unmatched gaps')

observed = []
for line in data.splitlines():
    if ' supply=' in line:
        between = int(line.split(' supply=')[1].split('/')[2])
        line += f' retire={between//2}/{between//2-10000}/10000'
    observed.append(line)
retired = '\n'.join(observed)
r = summarize(retired)
assert r['valid'], r['errors']
assert r['scored']['scan']['retire']['pending_us'] == r['scored']['scan']['supply']['between_us'] // 2
for bad in ('', ' retire=60000/50001/10000', ' retire=60000/50000'):
    assert not summarize(retired.replace(' retire=60000/50000/10000', bad, 1))['valid']
print('PASS observed retirement coverage and mixed-version rejection')

sampled = []
for line in retired.splitlines():
    if ' retire=' in line:
        pending = int(line.split(' retire=')[1].split('/')[0])
        line += f' cp={pending-12000}/10000/2000'
    sampled.append(line)
cp_log = '\n'.join(sampled)
r = summarize(cp_log)
assert r['valid'], r['errors']
assert r['scored']['scan']['cp']['after_observation_us'] == 120000
left_cp = r['by_phase']['left']['scan']['cp']
assert left_cp['coverage_pct'] == 96.67 and left_cp['after_pct'] == 17.24
unseen = summarize(cp_log.replace(' cp=48000/10000/2000', ' cp=0/0/60000'))
assert unseen['valid'] and unseen['by_phase']['left']['scan']['cp']['after_pct'] is None
for bad in ('', ' cp=48001/10000/2000', ' cp=48000/10000'):
    assert not summarize(cp_log.replace(' cp=48000/10000/2000', bad, 1))['valid']
print('PASS exact CP observation accounting and legacy rows')

app = ' app=2/15/13/0/1/3400/3/12/9/4/0/3800'
sample = cp_log.replace(' poll=1/0/0/1/0/4', ' poll=1/0/0/1/0/4' + app)
r = summarize(sample)
assert r['valid'], r['errors']
assert r['scored']['app_waits']['fixed']['calls'] == 36
assert r['by_part']['right']['app_waits']['adaptive']['blocks_per_call'] == 4
assert r['by_phase']['control']['app_waits']['fixed']['wall_us_per_call'] == 1700
assert summarize(cp_log)['scored']['app_waits'] is None
for bad in ('', app.replace('/13/0/', '/13/1/'), app.replace('/15/', '/1/'),
            app.replace('/9/4/', '/1/4/'), app.replace('/3800', '/4294967296')):
    assert not summarize(sample.replace(app, bad, 1))['valid']
print('PASS application wait groups, counter ranges and legacy logs')

def timed_rows(missing=False):
    for line in sample.splitlines():
        if ' cp=' in line:
            n = int(line.split(' scan=')[1].split('/')[0])
            line += (f' stages=0/0/0/0/0/0/0/0/{n}' if missing else
                     f' stages={n}/{160000*n}/{80000*n}/{4000*n}/{8000*n}/{64000*n}/{4000*n}/{2000*n}/0')
        yield line


timed = '\n'.join(timed_rows())
r = summarize(timed)
assert r['valid'], r['errors']
s = r['scored']['scan']['slow_scan']
assert s['pairs'] == 102 and s['us'] == 16320000 and s['share_pct']['lease_us'] == 40
assert s['clear_overlap_us'] == 204000 and r['by_phase']['notification']['scan']['slow_scan']['pairs'] == 33
assert 'slow_scan' not in summarize(sample)['scored']['scan']
empty = summarize('\n'.join(timed_rows(True)))
assert empty['valid'] and empty['scored']['scan']['slow_scan']['share_pct']['copy_us'] is None
stages = ' stages=6/960000/480000/24000/48000/384000/24000/12000/0'
assert stages in timed
for bad in ('', stages.replace('960000', '960001'), stages.replace('/12000/', '/48001/'),
            stages.replace('=6/', '=5/'), stages[:-1]+'1', stages[:-2], ' stages=0/0/0/0/0/0/0/0/0'):
    assert not summarize(timed.replace(stages, bad, 1))['valid']
print('PASS clipped long scan intervals and legacy rows')

def with_path():
    for line in timed.splitlines():
        if ' stages=' in line:
            n = int(line.split(' stages=')[1].split('/')[0])
            line += (f' path=0/{n*3000}/0/0/{n*1000}/0/'
                     f'{n*10000}/{n*50000}/{n*15000}/{n*2000}/{n*3000}')
        yield line


routed = '\n'.join(with_path())
r = summarize(routed)
assert r['valid'], r['errors']
st = r['scored']['scan']['slow_scan']
assert st['admission']['share_pct']['capture_us'] == 75
assert st['upstream']['share_pct']['before_cp_us'] == 62.5
assert r['by_phase']['notification']['scan']['slow_scan']['admission']['retain_us'] == 33000
assert 'admission' not in summarize(timed)['scored']['scan']['slow_scan']
path = ' path=0/18000/0/0/6000/0/60000/300000/90000/12000/18000'
assert path in routed
for bad in ('', path.replace('/6000/', '/6001/'), path.replace('300000', '299999'), path[:-6]):
    assert not summarize(routed.replace(path, bad, 1))['valid']
print('PASS entry, admission and clipped producer accounting')

move = ' move=3/700/2/4/600/1'
moving = routed.replace(app, app + move)
r = summarize(moving)
assert r['valid'], r['errors']
assert r['scored']['handover']['hint_calls'] == 54
assert r['scored']['handover']['drain_us'] == 10800
assert r['by_phase']['notification']['handover']['hint_over200'] == 12
assert r['by_part']['right']['handover']['drain_us_per_call'] == 150
assert summarize(routed)['scored']['handover'] is None
empty = summarize(moving.replace(move, ' move=0/0/0/0/0/0'))
assert empty['valid'] and empty['scored']['handover']['hint_us_per_call'] is None
for bad in ('', ' move=1/201/1', ' move=1/500/2/0/0/0', ' move=0/1/0/0/0/0',
            ' move=1/200/1/0/0/0', ' move=0/0/0/1/4294967296/0', ' move=0/0/0/1/200/1'):
    assert not summarize(moving.replace(move, bad, 1))['valid']
print('PASS handover fields, timings, mixed and legacy rows')

drain = ' drain=450/20/90/40/2/510/1/90/1/0'
profiled = moving.replace(move, move + drain)
r = summarize(profiled)
assert r['valid'], r['errors']
t = r['scored']['handover']['drain_detail']
assert t['share_pct']['app_us'] == 75 and t['submit_op_us_per_call'] == 255
assert t['runtime_us'] == 360 and t['other_op_calls'] == 18
assert r['by_phase']['notification']['handover']['drain_detail']['idle_us'] == 540
assert r['by_part']['right']['handover']['drain_detail']['map_op_calls'] == 3
assert r['by_part']['right']['mean_submit_us'] == summarize(moving)['by_part']['right']['mean_submit_us']
assert 'drain_detail' not in summarize(moving)['scored']['handover']
z = summarize(profiled.replace(move + drain, ' move=0/0/0/0/0/0 drain=0/0/0/0/0/0/0/0/0/0'))
assert z['valid'] and z['scored']['handover']['drain_detail']['share_pct']['idle_us'] is None
for bad in ('', drain[:-2], drain.replace('450', '451'), drain.replace('510', '511'),
            drain.replace('/2/510', '/3/510'), drain.replace('/1/90/1/0', '/0/90/2/0')):
    assert not summarize(profiled.replace(drain, bad, 1))['valid']
print('PASS drain stage and operation totals, legacy and mixed versions')

owner = ' owner=2/350/3/300/1/2/60'
traced = profiled.replace(drain, drain + owner)
r = summarize(traced)
assert r['valid'], r['errors']
detail = r['scored']['handover']['drain_detail']['owner']
assert detail['first_ready_pct'] == 50 and detail['other_us'] == 720
assert detail['ring_outside_delay_us'] == 900
assert r['by_phase']['notification']['handover']['drain_detail']['owner']['delay_calls'] == 18
assert 'owner' not in summarize(profiled)['scored']['handover']['drain_detail']
assert summarize(traced.replace(owner, ' owner=0/0/0/0/0/0/0'))['valid']
for bad in ('', owner[:-2], owner.replace('350', '280'), owner.replace('350', '400'),
            owner.replace('/3/', '/0/'), owner.replace('/1/', '/3/'), ' owner=2/350/0/0/1/2/40',
            ' owner=2/350/1/1/1/0/40', ' owner=0/0/3/0/0/0/0'):
    assert not summarize(traced.replace(owner, bad, 1))['valid']
print('PASS application ring, nested delay and retirement timing')

probe = ' probe=4/4/0/0'
measured = traced.replace(owner, owner + probe)
def coverage(text):
    r = summarize(text)
    assert r['valid'], r['errors']
    return r['scored']['handover']['drain_detail']['owner']
assert coverage(measured)['coverage'] == 'complete'
assert coverage(traced)['coverage'] == 'unverified'
zero = ' owner=0/0/0/0/0/0/0'
assert coverage(traced.replace(owner, zero))['coverage'] == 'unavailable'
assert coverage(measured.replace(owner, zero))['coverage'] == 'no_ring_wait'
partial = coverage(measured.replace(probe, ' probe=4/3/1/40', 1))
assert partial['coverage'] == 'incomplete' and partial['invalid_app_us'] == 40
assert partial['other_us'] is None and partial['first_ready_pct'] is None
for bad in ('', ' probe=5/5/0/0', ' probe=4/3/0/0', ' probe=4/4/1/41',
            ' probe=4/4/0/1', ' probe=4/4/4/0', ' probe=0/0/0/0', ' probe=3/4/1/0'):
    assert not summarize(measured.replace(probe, bad, 1))['valid']
print('PASS independent owner probe coverage, missing, invalid and legacy samples')

steps = ' irqstep=3/2/1'
paced = measured.replace(probe, probe + steps)
assert coverage(paced)['irq_sleeps'] == 54 and coverage(paced)['long_sleeps'] == 18
assert 'irq_sleeps' not in coverage(measured)
for bad in ('', ' irqstep=3/4/1', ' irqstep=4/3/1', ' irqstep=3/1/1', ' irqstep=3/3/2'):
    assert not summarize(paced.replace(steps, bad, 1))['valid']
print('PASS owner IRQ sleep totals and legacy evidence')

shadow = ' shadow=14/15/4/1200/2/540/1/77/1/99/0/0'
observed = paced.replace(steps, steps + shadow)
sample = summarize(observed)
assert sample['valid'], sample['errors']
cap = sample['scored']['handover']['capture_shadow']
assert cap['calls'] == 22*18 and cap['us'] == 1931*18
assert cap['groups']['same']['mean_us'] == 300 and cap['groups']['regressed']['mean_us'] is None
assert cap['groups']['advanced']['calls'] == 36 and cap['groups']['expired']['us'] == 1386
assert sample['by_phase']['notification']['handover']['capture_shadow']['calls'] == 22*6
assert 'capture_shadow' not in summarize(paced)['scored']['handover']
empty = summarize(observed.replace(shadow, ' shadow=' + '/'.join(['0']*12)))
assert empty['valid'] and empty['scored']['handover']['capture_shadow']['same_time_pct'] is None
for bad in ('', shadow[:-2], shadow.replace('14/', '0/'), shadow.replace('1200','4294967296')):
    assert not summarize(observed.replace(shadow,bad,1))['valid']
print('PASS locked capture shadow, independent groups, legacy and malformed rows')

tagged = []
for line in logged.splitlines():
    if ' scan=' in line:
        pairs = int(line.split(' scan=')[1].split('/')[0])
        line += f' layout=1/0/0/0/0/0/{pairs-1}/1'
    tagged.append(line)
layouts = '\n'.join(tagged)
report = summarize(layouts)
assert report['valid'], report['errors']
layout = report['scored']['scan']['layout']
assert layout['sampled'] == 114 and layout['counts']['full'] == 90
assert layout['counts']['default_rect'] == 12 and layout['explicit_pct'] == 78.95
assert 'layout' not in summarize(logged)['scored']['scan']
for bad in ('', ' layout=0/0', ' layout=1/0/0/0/0/0/999/1'):
    assert not summarize(layouts.replace(' layout=1/0/0/0/0/0/5/1', bad, 1))['valid']
print('PASS scan layout bins, legacy rows and inconsistent coverage')

def with_rotation(line):
    if ' layout=' not in line:
        return line
    total = sum(map(int, line.split(' layout=')[1].split('/')))
    return line + f' rotate=2/0/{total-2}/0/0/0/1/0 jobs=1/4/2/3/3/1/123/45'
rotated = '\n'.join(map(with_rotation, layouts.splitlines()))
report = summarize(rotated)
assert report['valid'], report['errors']
scan = report['scored']['scan']
assert scan['rotation']['two'] == 90 and scan['rotation']['wrapped'] == 12
assert scan['jobs']['same_gap_us'] == 1476 and scan['jobs']['different'] == 24
assert 'jobs' not in summarize(layouts)['scored']['scan']
for bad in ('', ' rotate=0', ' rotate=2/0/6/0/0/0/0/0 jobs=1/4/2/3/3/1/123/45',
            ' rotate=2/0/5/0/0/0/8/0 jobs=1/4/2/3/3/1/123/45',
            ' rotate=2/0/5/0/0/0/0/0 jobs=1/4/2/3/3/3/123/45',
            ' rotate=2/0/5/0/0/0/0/0 jobs=1/4/2/3/0/1/123/45'):
    assert not summarize(rotated.replace(' rotate=2/0/5/0/0/0/1/0 jobs=1/4/2/3/3/1/123/45', bad, 1))['valid']
print('PASS scan allocation rotation, job boundaries and legacy layouts')

outputs = '\n'.join(line + (' direct=0' if ' jobs=' in line else '') for line in rotated.splitlines())
report = summarize(outputs)
assert report['valid'], report['errors']
assert report['scored']['scan']['outputs'] == dict(copied=114, direct=0)
assert not summarize(outputs.replace(' direct=0', '', 1))['valid']
assert not summarize(outputs.replace(' direct=0', ' direct=9'))['valid']
mixed = outputs.replace(' layout=1/0/0/0/0/0/5/1 rotate=2/0/5/',
                        ' layout=1/0/0/0/0/0/4/1 rotate=2/0/4/')
mixed = mixed.replace(' rotate=2/0/4/0/0/0/1/0 jobs=1/4/2/3/3/1/123/45 direct=0',
                      ' rotate=2/0/4/0/0/0/1/0 jobs=1/4/2/3/3/1/123/45 direct=1')
report = summarize(mixed)
assert report['valid'], report['errors']
assert report['scored']['scan']['outputs'] == dict(copied=108, direct=6)
assert report['scored']['scan']['interface_hz'] is None
assert report['scored']['scan']['copy_scan_buckets'] is None
assert report['scored']['sampled_busy_us_per_copy'] is None
assert report['by_part']['left']['sampled_busy_us_per_copy'] is None
print('PASS separate copy and direct totals, no mixed copy attribution')

window = ' window=3/4500/2/1/2'
released = observed.replace(shadow, shadow + window)
report = summarize(released)
assert report['valid'], report['errors']
assert report['scored']['handover']['issuer_window'] == dict(
    calls=54, us=81000, sleeps=36, timers=18, captures=36)
assert 'issuer_window' not in summarize(observed)['scored']['handover']
assert summarize(released.replace(window, ' window=0/0/0/0/1', 1))['valid']
for bad in ('', ' window=3/4000/0/1/0', ' window=3/4000/4/1/0', ' window=0/1/0/0/0',
            ' window=1/4294967296/1/0/0', ' window=0/0/0/0'):
    assert not summarize(released.replace(window,bad,1))['valid']
print('PASS issuer window totals, straddling captures, mixed and legacy logs')

peak = ' peak=1/2/0'
reduced = released.replace(window, window + peak)
report = summarize(reduced)
assert report['valid'], report['errors']
assert report['scored']['peak_votes'] == dict(accepted=18, busy=36, failed=0)
assert report['by_part']['left']['peak_votes'] == dict(accepted=3, busy=6, failed=0)
assert report['by_phase']['notification']['peak_votes']['accepted'] == 6
assert summarize(released)['scored']['peak_votes'] is None
for bad in ('', ' peak=100/0/0', ' peak=0/4294967296/0', ' peak=2/0', ' peak=0/0/-1'):
    assert not summarize(reduced.replace(peak, bad, 1))['valid']
print('PASS early top-bin vote outcomes, count limits, mixed and historical logs')

surface = ' surface=6/0/1/1/1/3/2/3/4/2/0/3/1'
for base in (released, reduced):
    audited = base.replace(peak if base == reduced else window, (peak if base == reduced else window) + surface)
    report = summarize(audited)
    assert report['valid'], report['errors']
    assert report['scored']['surface_audit']['exact'] == 54
    assert report['scored']['surface_audit']['sample_skew'] == 0
    assert report['by_part']['left']['surface_audit']['many_maps'] == 6
    assert report['by_phase']['notification']['surface_audit']['one_map'] == 24
    for bad in ('', surface[:-2], surface + '/1', surface.replace('6/', '9/'),
                surface.replace('/2/3/', '/9/3/'), surface.replace('/4/', '/4294967296/')):
        assert not summarize(audited.replace(surface, bad, 1))['valid']
    probe = ' dpu=1/5/0/0/5/5/0/3/1'
    sampled = audited.replace(surface, surface + probe)
    assert summarize(sampled)['valid']
    assert summarize(sampled)['scored']['surface_audit']['dpu']['busy'] == 54
    scope = ' scope=0/0/1/1/1/0/3'
    scoped = sampled.replace(probe, probe + scope)
    assert summarize(scoped)['valid']
    assert summarize(scoped)['scored']['surface_audit']['scope']['matched'] == 54
    assert 'scope' not in summarize(sampled)['scored']['surface_audit']
    for bad in ('', scope[:-2], scope + '/1', scope[:-1] + '6', scope[:-1] + '4294967296'):
        assert not summarize(scoped.replace(scope, bad, 1))['valid']
    assert 'dpu' not in report['scored']['surface_audit']
    for bad in ('', probe[:-2], probe + '/0', probe.replace('1/5/', '4/5/'),
                probe.replace('/3/', '/7/'), probe.replace('/3/', '/4294967296/')):
        assert not summarize(sampled.replace(probe, bad, 1))['valid']
assert summarize(released)['scored']['surface_audit'] is None
print('PASS surface coverage, partial snapshots, malformed and mixed ownership logs')

chain = ' chain=2/2/100/1/1/15/45/1/0/23/1/0/2/21'
chains = outputs.replace(' direct=0', ' direct=0' + chain)
report = summarize(chains)
assert report['valid'], report['errors']
assert 'chain' not in summarize(outputs)['scored']['scan']
assert report['scored']['scan']['chain']['uncaptured'] == dict(
    pairs=24, same_submit_thread=24, gap_us=1200, wait_ok=12, wait_on_next_thread=12, to_wait_us=180, after_wait_us=540)
assert report['by_phase']['control']['scan']['chain']['captured']['after_wait_us'] == 63
for bad in ('', chain[:-3], chain.replace('2/2/', '1/2/'), chain.replace('2/2/', '3/2/'),
            chain.replace('100/', '99/'), chain.replace('15/', '95/'), chain.replace('1/1/', '1/2/'),
            chain.replace('2/21', '2/20'), chain.replace('1/1/', '0/0/'), chain.replace('100/', '4294967296/')):
    assert not summarize(chains.replace(chain, bad, 1))['valid']
assert not summarize(chains.replace(' direct=0', ''))['valid']
print('PASS same-client capture and fast wait subgroups, coverage and legacy logs')

route = ' route=1/0/30/2/1/5/7/0/35/1/19/1/1/0/0/6/7/8/0/6/0/0/0/0/0/0/0/0/0/45/12/0/0'
routed = chains.replace(chain, chain + route)
report = summarize(routed)
assert report['valid'], report['errors']
paths = report['scored']['scan']['submit_path']
assert paths['uncaptured']['before_entry_us'] == 360 and paths['captured']['issue_us'] == 96
assert paths['different']['unknown_us'] == 540 and paths['captured']['early'] == 12
assert 'submit_path' not in summarize(chains)['scored']['scan']
for bad in ('', route[:-2], route.replace('30/', '31/'), route.replace('/19/', '/31/'),
            route.replace('/1/19/', '/0/19/'), route.replace('1/0/30', '1/1/30'),
            route.replace('1/0/30', '2/0/30'), route.replace('35/', '2100000/'),
            route.replace('35/', '4294967296/'), route.replace('/0/45/', '/1/44/')):
    assert not summarize(routed.replace(route, bad, 1))['valid']
assert not summarize(routed.replace(chain, ''))['valid']
print('PASS submit paths, exact time partition, crossing waits, missing matches and legacy logs')

clock = ' clock=114/0/1234/0/0/0/0/0/0/0/0/0/0/0/0'
timed = routed.replace(route, route + clock)
report = summarize(timed)
assert report['valid'], report['errors']
assert report['by_phase']['control']['scan']['clock']['sent'] == 342
assert 'clock' not in summarize(routed)['scored']['scan']
for bad in ('', clock[:-2], clock.replace('114/', '4294967296/'), clock[:-1] + '1',
            clock.replace('1234/0/0', '1234/0/1'), clock.replace('1234/0/0/0', '1234/0/0/2')):
    assert not summarize(timed.replace(clock, bad, 1))['valid']
assert not summarize(timed.replace(route, ''))['valid']
print('PASS notification and cross-client time partitions, malformed and historical input')
# Captured wait to entry 13 us, store to entry 11 us. All 45 us of
# cross-client context time must also be accounted for when fully matched.
busy_route = (' route=1/0/30/2/1/5/7/0/35/1/19/1/0/13/0/0/0/8/0/6/1/11/'
              '1/0/0/0/0/45/0/0/12/0/0')
busy_clock = ' clock=114/0/1234/0/1/3/8/0/0/1/1/2/3/4/35'
busy_run = timed.replace(route + clock, busy_route + busy_clock)
checked = summarize(busy_run)
assert checked['valid'], checked['errors']
assert checked['scored']['scan']['clock']['select_us'] == 420
for wrong in (busy_clock[:-2] + '34', busy_clock.replace('/3/8/', '/3/9/'),
              busy_clock.replace('/1/3/8/', '/0/3/8/'), busy_clock.replace('/1/3/8/', '/1/0/11/')):
    assert not summarize(busy_run.replace(busy_clock, wrong, 1))['valid']

stream = ' stream=1/8/8/200/160/3/8/9/5/8/1/5/0'
scanned = busy_run.replace(busy_clock, busy_clock + stream)
checked = summarize(scanned)
assert checked['valid'], checked['errors']
assert checked['scored']['scan']['stream']['walk_us'] == 60
assert 'stream' not in summarize(busy_run)['scored']['scan']
for bad in ('', stream[:-2], stream.replace('/200/', '/159/'), stream.replace('/8/8/', '/7/7/'),
            stream.replace('/8/8/', '/6/6/'), stream.replace('/8/8/', '/8/0/'),
            stream.replace('/3/8/', '/4/8/'), stream.replace('/9/5/', '/9/4/'), stream[:-1] + '1'):
    assert not summarize(scanned.replace(stream, bad, 1))['valid']
assert not summarize(scanned.replace(busy_clock, ''))['valid']
assert summarize(scanned.replace(stream, ' stream=' + '0/' * 12 + '1'))['valid']
print('PASS stream scan coverage, route/audit timing, partial samples and malformed input')
