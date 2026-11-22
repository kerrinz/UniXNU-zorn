"""Compare Metal surface imports and Turnip BO reuse across the same two reporter snapshots."""
import hashlib
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
from inspect_ios26_gpu_journal248 import decode_journal, inspect_journal
from inspect_ios26_scalar_timing287 import inspect as inspect_reports


def counters(table):
    fields = {}
    for pattern, names in [
        (r'^TUC look (\d+) hit (\d+) put (\d+) evict (\d+) flush (\d+)$',
         ('bo_lookups','bo_hits','bo_inserts','bo_evictions','bo_flushes')),
        (r'^N no-copy (\d+) dealloc (\d+)/(\d+) surface (\d+)/(\d+)$',
         ('no_copy_calls','no_copy_releases','no_copy_created','surface_releases','surface_created')),
        (r'^G commit-to-complete n=(\d+) ', ('completed_callbacks',)),
    ]:
        matches = list(re.finditer(pattern, table, re.M))
        if len(matches) != 1:
            raise ValueError('Missing or duplicate reporter counter: '+pattern)
        fields.update(zip(names, map(int,matches[0].groups())))
    return fields


def inspect(record):
    timing = record['render_timing']
    raw = Path(record['raw']['path']).read_bytes()
    if hashlib.sha256(raw).hexdigest() != record['raw']['sha256']:
        raise ValueError('CDC archive differs')
    prefix = b'K80 GPU PROGRESS '+record['boot_tag'].encode()+b' seq='
    rows = re.findall(re.escape(prefix)+rb'[^\r\n]+', raw)
    if len(rows)!=30 or any(not row.startswith(prefix+str(i).encode()+b',') for i,row in enumerate(rows)):
        raise ValueError('Incomplete boot progress')
    fragments = []
    for row in rows:
        field, = re.findall(rb',jl=([^,]+),jb=([^,]*)(?=,|$)',row)
        fragments.append(decode_journal(*field))
    receipt, stream = inspect_journal(fragments)
    if not timing['complete_rpc_window'] or receipt['sha256']!=timing['stream_sha256'] or len(stream)!=timing['published_bytes']:
        raise ValueError('Incomplete native timing stream')
    start, stop = inspect_reports(stream,timing['reporter_tag'])['reports']
    before, after = (counters(r['raw_table']) for r in (start,stop))
    delta = {k:after[k]-before[k] for k in before}
    if min(delta.values())<0 or stop['uptime_us']<=start['uptime_us']:
        raise ValueError('Regressing reporter window')
    rpc=timing['native_rpc_window']['methods']
    return dict(boot_tag=record['boot_tag'], raw_sha256=record['raw']['sha256'],
                reporter_window_us=[start['uptime_us'],stop['uptime_us']], frontend_delta=delta,
                rpc_counts={name:rpc[str(i)]['count'] for name,i in [('alloc',2),('map',3),('import',16)]})


if __name__=='__main__':
    print(json.dumps([inspect(json.loads(Path(path).read_bytes())) for path in sys.argv[1:]],indent=2))
