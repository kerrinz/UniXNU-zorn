"""Validate frozen scaler timings from same-boot progress rows and the native 2-TE interval."""
import base64
import re
import struct


def inspect(rows, tag, pair):
    if not re.fullmatch('[0-9a-f]{32}',tag) or len(rows) > 30:
        raise ValueError('Invalid native scaler capture')
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    record = None
    copies = 0
    for i,row in enumerate(rows):
        if not row.startswith(prefix+str(i).encode()+b',') or len(row)>3070:
            raise ValueError('Unexpected native scaler progress frame')
        if b',sc530=' not in row:
            continue
        field = re.search(rb',sc530=([A-Za-z0-9+/]{54}==)(?=,|$)',row)
        if not field or row.count(b',sc530=') != 1:
            raise ValueError('Invalid native scaler data')
        raw = base64.b64decode(field[1],validate=True)
        if base64.b64encode(raw)!=field[1] or (record is not None and raw!=record):
            raise ValueError('Native scaler data changed or has invalid padding')
        record=raw
        copies+=1
    if record is None:
        return None
    start, stop, *totals=struct.unpack('<10I',record)
    if not pair or not pair['two_te']['start_us']<=start<stop<=pair['two_te']['stop_us']:
        raise ValueError('Native scaler experiment outside 2-TE interval')
    if min(totals)<=0 or sum(totals)>stop-start:
        raise ValueError('Impossible native scaler timings')
    return dict(start_us=start,stop_us=stop,copies=copies,layers_per_mode_per_group=128,
                groups=[dict(v528_us=a,v529_us=b) for a,b in zip(totals[::2],totals[1::2])],
                v528_us_per_layer=sum(totals[::2])/512,v529_us_per_layer=sum(totals[1::2])/512)
