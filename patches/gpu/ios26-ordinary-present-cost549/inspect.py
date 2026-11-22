"""Decode two cumulative v278 CPU presenter snapshots from one native timing interval."""
import base64
import re
import struct


def inspect(rows, tag, armed_us, fast_stop_us):
    if not re.fullmatch('[0-9a-f]{32}',tag):raise ValueError('Invalid boot tag')
    pair=None
    for seq,row in enumerate(rows):
        if not row.startswith(f'K80 GPU PROGRESS {tag} seq={seq},'.encode()) or len(row)>3070:
            raise ValueError('Invalid progress record')
        if b',cw549=' not in row:continue
        field=re.search(rb',cw549=([A-Za-z0-9+/=]{172})(?=,|$)',row)
        if not field or row.count(b',cw549=')!=1:raise ValueError('Invalid cost field')
        value=base64.b64decode(field[1],validate=True)
        if len(value)!=128 or (pair is not None and pair!=value):raise ValueError('Invalid cost pair')
        pair=value
    if pair is None:return None
    a,b=struct.unpack('<16I',pair[:64]),struct.unpack('<16I',pair[64:])
    for row in (a,b):
        if row[0]!=278 or row[4] not in (1,2,3,4) or row[14] or row[8]>row[7]:
            raise ValueError('Invalid cost schema or values')
        if row[1]+row[12]+row[13]>row[11]:raise ValueError('Invalid dispositions')
    if not armed_us<=a[2]*1000 or (b[2]+1)*1000>fast_stop_us or b[2]-a[2]<8000:
        raise ValueError('Cost samples outside measured fast interval')
    if any(b[k]<a[k] for k in (1,*range(5,14))) or b[1]==a[1]:
        raise ValueError('Cost counters regressed or no completed copy')
    names=('queue','software_pacing','lease_wall','lease_call','cache_acquire','show')
    frames=b[1]-a[1]
    delta=dict(zip(names,[b[i]-a[i] for i in range(5,11)]))
    return dict(start_ms=a[2],stop_ms=b[2],copied_frames=frames,
                attempts=b[11]-a[11],pending=b[12]-a[12],terminals=b[13]-a[13],
                cumulative_delta_us=delta,mean_us_per_completed_copy={k:v/frames for k,v in delta.items()},
                scope='Presenter counters summed over the interval, including retries. Queue time may overlap work; lease_call is part of lease_wall. No physical FPS.')
