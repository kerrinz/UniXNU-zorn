#!/usr/bin/env python3
"""Recover independently bound kernel records when the Metal journal is unpaired."""
import re

from inspect_ios26_early_dsi381 import inspect as inspect_progress_envelope
from inspect_ios26_gpu_kernel266 import FIELDS, assess
from inspect_ios26_gpu_surface246 import decode_surface


def inspect(raw, tag):
    progress = inspect_progress_envelope(raw, tag, 0)
    count = progress['progress_frames']
    rows = raw.split(b'\r\n', count)[:count]
    task, ledgers, unpaired = None, [], []
    frozen = None

    def field(row, name):
        match = re.findall(rb',' + name + rb'=([^,]+)', row)
        if len(match) != 1:
            raise ValueError(f'Missing or repeated {name.decode()} field')
        return match[0]

    for row in rows:
        worker = {key.decode(): int(field(row, key)) for key in (b'state', b'smr')}
        payload = field(row, b'kt').split(b'/')
        valid = (len(payload) == len(FIELDS) + 1 and payload[0] in (b'0', b'1')
                 and all(re.fullmatch(rb'[0-9a-f]{8}', word) for word in payload[1:]))
        if not valid or (payload[0] == b'1') != (worker['state'] == 3):
            raise ValueError('Unexpected kernel task report envelope')
        values = [int(word, 16) for word in payload[1:]]
        if payload[0] == b'1':
            if frozen is not None and values != frozen:
                raise ValueError('Kernel task snapshot changed')
            frozen = values
            task = assess(values, True, worker)
        ledgers.append(decode_surface(field(row, b'kp')))
        native, stderr = (field(row, key).split(b'/') for key in (b'au', b'mp'))
        native_id = int(native[0], 16), int(native[1])
        stderr_id = int(stderr[0], 16), int(stderr[1])
        if native_id[0] and stderr_id[0] and native_id != stderr_id:
            unpaired.append(dict(native_unique=native_id[0], native_pid=native_id[1],
                                 stderr_unique=stderr_id[0], stderr_pid=stderr_id[1]))
    present = next((record for record in reversed(ledgers) if record['available']), None)
    if not task or not task['task_complete'] or not unpaired:
        raise ValueError('Expected independent kernel task success and unpaired observer identities')
    return dict(progress_frames=count, known_kernel_task=task, last_known_present=present,
                unpaired_identity_rows=len(unpaired), last_unpaired_identity=unpaired[-1],
                Metal_journal_qualified=False, link_timing_qualified=False)
