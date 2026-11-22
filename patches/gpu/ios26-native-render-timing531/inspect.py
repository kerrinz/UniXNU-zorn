"""Reassemble the real backboardd journal and decode its two bounded scalar snapshots."""
from pathlib import Path
import re
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[3]/'scripts'))
from inspect_ios26_gpu_journal248 import decode_journal, inspect_journal
from inspect_ios26_scalar_timing287 import inspect as inspect_scalar


def inspect(rows, boot_tag, reporter_tag):
    if len(rows)!=30 or not all(re.fullmatch('[a-f0-9]{32}',tag) for tag in (boot_tag, reporter_tag)):
        raise ValueError('Expected a complete same-boot progress series and a pinned reporter')
    records=[]
    for seq,row in enumerate(rows):
        prefix=f'K80 GPU PROGRESS {boot_tag} seq={seq},'.encode()
        if (not row.startswith(prefix) or len(row)>3070 or
                row.count(b',jl=')!=1 or row.count(b',jb=')!=1):
            raise ValueError('Malformed timing progress record')
        match=re.search(rb',jl=([^,]+),jb=([^,]*)(?=,|$)',row)
        if not match:
            raise ValueError('Missing journal descriptor or body')
        records.append(decode_journal(*match.groups()))
    receipt,stream=inspect_journal(records)
    timing=inspect_scalar(stream,reporter_tag)
    last=receipt['last']
    verified=bool(last and not last['gaps'] and not receipt['pending_checksum_prefixes']
                  and last['published']==len(stream))
    return dict(boot_tag=boot_tag,reporter_tag=reporter_tag,received_bytes=len(stream),
                published_bytes=last['published'] if last else None,
                stream_sha256=receipt['sha256'],published_prefix_verified=verified,
                complete_rpc_window=verified and timing['native_RPC_complete'],
                native_rpc_window=timing['native_RPC_window'] if verified else None,
                samples=[dict(uptime_us=item['uptime_us'],values=item['values']) for item in timing['reports']],
                incomplete_report_bytes=timing['partial_bytes'])
