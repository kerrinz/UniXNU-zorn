"""Recover the latest consecutive backboardd Metal commits in a verified CDC journal."""
import hashlib
import json
from pathlib import Path
import re
import statistics
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
from inspect_ios26_gpu_journal248 import decode_journal, inspect_journal
from inspect_ios26_scalar_timing287 import inspect as inspect_reports

COMMIT = re.compile(r'K(\d+) t=(\d+)\.(\d{3})s rp(\d+) dr(\d+) kpx(\d+) cs(\d+) bl(\d+) ctc=(\d+)us')


DETAIL = re.compile(r'E(\d+) age=(\d+)us scheduled=(-?\d+)us')


def scheduled_intervals(table, rows):
    """The frontend publishes scheduling detail only for its newest four commits."""
    commits = {row['index']: row for row in rows[-4:]}
    intervals = {}
    for line in table.splitlines():
        if not re.match(r'^E\d', line):
            continue
        match = DETAIL.fullmatch(line)
        if not match:
            raise ValueError('Malformed scheduling detail')
        index, age, scheduled = map(int, match.groups())
        if index not in commits or index in intervals or scheduled < -1:
            raise ValueError('Unexpected scheduling detail identity or time')
        row = commits[index]
        callback = row['callback_us']
        # Timestamps are taken independently on two callback threads. Keep a
        # missing or out-of-order delivery observable without subtracting it.
        paired = callback > 0 and 0 <= scheduled <= callback
        intervals[index] = dict(index=index,passes=row['passes'],draws=row['draws'],
                                buffer_age_us=age,commit_to_schedule_us=scheduled if scheduled>=0 else None,
                                commit_to_callback_us=callback or None,
                                schedule_to_callback_us=callback-scheduled if paired else None)
    if intervals.keys() != commits.keys():
        raise ValueError('Incomplete scheduling detail for the recent commits')
    return [intervals[i] for i in sorted(intervals)]


def inspect(path):
    record = json.loads(path.read_bytes())
    timing = record['render_timing']
    raw = Path(record['raw']['path']).read_bytes()
    if hashlib.sha256(raw).hexdigest() != record['raw']['sha256']:
        raise ValueError('CDC archive differs')
    tag = record['boot_tag'].encode()
    frames = re.findall(rb'K80 GPU PROGRESS '+tag+rb' seq=\d+,[^\r\n]*', raw)
    if len(frames) != 30 or not all(row.startswith(b'K80 GPU PROGRESS '+tag+b' seq='+str(i).encode()+b',')
                                    for i,row in enumerate(frames)):
        raise ValueError('Incomplete tagged progress sequence')
    records = []
    for row in frames:
        journal, = re.findall(rb',jl=([^,]+),jb=([^,]*)(?=,|$)', row)
        records.append(decode_journal(*journal))
    receipt, stream = inspect_journal(records)
    if not timing['complete_rpc_window'] or len(stream) != timing['published_bytes'] or receipt['sha256'] != timing['stream_sha256']:
        raise ValueError('Incomplete reporter stream')
    first, last = inspect_reports(stream, timing['reporter_tag'])['reports']
    bins = {}
    limits = [(0,11000),(11000,16700),(16700,33000),(33000,200000)]
    for line in last['raw_table'].splitlines():
        if not re.match(r'^FA[0-9]',line): continue
        match = re.fullmatch(r'FA([0-3]) n(\d+) I(\d+) pg(\d+) enc(\d+) res(-?\d+) kpx(\d+) hv(\d+)',line)
        if not match: raise ValueError('Invalid render interval aggregate')
        slot,n,interval,previous,age,residual,pixels,heavy = map(int,match.groups())
        low, high = limits[slot]
        if slot in bins or not n or not low <= interval < high or heavy > n:
            raise ValueError('Invalid render interval bin')
        bins[slot] = dict(count=n, bounds_us=[low,high],mean_interval_us=interval,
                          previous_callback_us=previous,buffer_age_us=age,residual_us=residual)
    rows = []
    for line in last['raw_table'].splitlines():
        if not re.match(r'^K\d', line): continue
        match = COMMIT.fullmatch(line)
        if not match: raise ValueError('Invalid commit record')
        index, sec, ms, passes, draws, kpx, dispatches, blits, callback = map(int, match.groups())
        rows.append(dict(index=index, ms=sec*1000+ms, passes=passes, draws=draws, kpx=kpx,
                         dispatches=dispatches, blits=blits, callback_us=callback))
    rows.reverse()
    if len(rows) < 2 or len(rows) > 20 or any(b['index'] != a['index']+1 or b['ms'] < a['ms']
                                             for a,b in zip(rows,rows[1:])):
        raise ValueError('No consecutive commit interval')
    elapsed_ms = rows[-1]['ms'] - rows[0]['ms']
    if elapsed_ms <= 0 or rows[0]['ms']*1000 < first['uptime_us'] or rows[-1]['ms']*1000 > last['uptime_us']:
        raise ValueError('Commit interval outside reporter window')
    completed = [r['callback_us'] for r in rows if r['callback_us']]
    histogram = {}
    for row in rows:
        workload = (row['passes'],row['draws'],row['kpx'],row['dispatches'],row['blits'])
        histogram.setdefault(workload,[]).append(row['callback_us'])
    return dict(version=record['version'],boot_tag=record['boot_tag'],cdc_sha256=record['raw']['sha256'],
                scheduled_intervals=scheduled_intervals(last['raw_table'],rows),
                render_interval_bins_cumulative=bins, count=len(rows), endpoints_ms=[rows[0]['ms'],rows[-1]['ms']],
                commits_per_second=1000*(len(rows)-1)/elapsed_ms,callback_samples=len(completed),
                median_callback_us=statistics.median(completed) if completed else None,
                groups=[dict(passes=k[0],draws=k[1],pixels_div_1024=k[2],dispatches=k[3],blits=k[4],
                             callbacks_us=v) for k,v in sorted(histogram.items())],
                physical_screen_fps_measured=False)


if __name__ == '__main__':
    print(json.dumps([inspect(Path(arg)) for arg in sys.argv[1:]],indent=2))
