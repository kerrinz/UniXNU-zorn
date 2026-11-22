#!/usr/bin/env python3
"""Decode the optional K80 VIG/QSEED3 snapshot without consuming other CDC fields."""

import base64
import re
import struct


PREFIX = b',vg475='
FIELD = re.compile(rb',vg475=([A-Za-z0-9+/]{187}=)(?=,|$)')
FIELDS = ('source_size', 'source_origin', 'destination_size', 'destination_origin',
          'address', 'stride', 'format', 'unpack', 'operation', 'multirect',
          'scaler_version', 'scaler_mode', 'phase_step_x', 'phase_step_y', 'preload',
          'scaler_source_size', 'scaler_destination_size')
STATUS = ('not_run', 'clock_unavailable', 'read_unavailable', 'route_changed', 'changed', 'observed')


def inspect(raw, tag):
    progress = b'K80 GPU PROGRESS ' + tag.encode('ascii') + b' '
    rows = raw.split(b'\r\n')
    sample = None
    copies = 0
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(progress):
            break
        if PREFIX not in row:
            continue
        match = FIELD.search(row)
        if row.count(PREFIX) != 1 or not match or len(row) + 2 > 3072:
            raise ValueError('Malformed VIG summary')
        payload = base64.b64decode(match[1], validate=True)
        if base64.b64encode(payload) != match[1]:
            raise ValueError('Noncanonical VIG summary')
        words = struct.unpack('<35I', payload)
        if sample is not None and words != sample:
            raise ValueError('VIG snapshot changed after publication')
        copies += 1
        sample = words
        rows[index] = row[:match.start()] + row[match.end():]

    if sample is None:
        return dict(state='unavailable', copies=0, pipes=[]), raw
    state = sample[0]
    if not 0 < state < len(STATUS) or (state != 5 and any(sample[1:])):
        raise ValueError('Invalid VIG snapshot state')
    pipes = []
    if state == 5:
        for start in (1, 18):
            pipe = dict(zip(FIELDS, sample[start:start + len(FIELDS)], strict=True))
            if pipe['address'] != 0xfc400000 or pipe['stride'] & 0xffff != 5760:
                raise ValueError('VIG scanout does not match the captured route')
            for key in ('source_size', 'source_origin', 'destination_size', 'destination_origin'):
                pipe[key] = [pipe[key] & 0xffff, pipe[key] >> 16]
            pipe['scaler_enabled'] = bool(pipe['scaler_mode'] & 1)
            pipes.append(pipe)
    return dict(state=STATUS[state], copies=copies, pipes=pipes), b'\r\n'.join(rows)
