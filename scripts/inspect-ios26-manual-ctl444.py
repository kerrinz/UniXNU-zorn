#!/usr/bin/env python3
"""Read the bounded K80 same-address CTL_START experiment."""

import argparse
import json
from pathlib import Path
import re
import runpy

from inspect_ios26_gpu_progress236 import WIRE_LIMIT


FIELD = re.compile(rb',mc444=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){8})(?=,|$)')
LINE = b'K80 GPU PROGRESS '


def decode(token):
    entry, status, count, retained, latch, ctl, dsi, frames, restore = (
        int(word, 16) for word in token.split(b'/'))
    if not (entry <= 6 and status <= 12 and count <= 1 and retained <= 1 and restore <= 6):
        raise ValueError('Manual command counters out of range')
    if (not count and (latch or ctl or dsi or frames)) or max(latch, ctl, dsi) > 50000:
        raise ValueError('Manual command timing lacks a valid transaction')
    if entry != 6 and (count or restore or status):
        raise ValueError('Manual command ran before the mode was established')
    if entry == 6 and not retained and restore != 6:
        raise ValueError('Manual command retired without a confirmed mode restoration')
    if not retained and count and (status != 12 or frames != 1 or not min(latch, ctl, dsi)):
        raise ValueError('Manual command retired without proven DSI output')
    return dict(entry_state=entry, command_status=status, command_count=count, retained=bool(retained),
                restore_state=restore, latch_us=latch-1 if latch else None, ctl_us=ctl-1 if ctl else None,
                dsi_us=dsi-1 if dsi else None, interface_frame_delta=frames,
                one_confirmed_transfer=entry == restore == 6 and count == frames == 1 and
                    status == 12 and not retained and bool(min(latch, ctl, dsi)))


def inspect(raw, boot_tag):
    here = Path(__file__).resolve().parent
    epss = runpy.run_path(str(here/'inspect-ios26-epss443.py'))
    cpu, wire = epss['inspect'](raw, boot_tag)
    lines = wire.split(b'\r\n')
    record = None
    copies = 0
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(LINE):
            break
        if b',mc444=' not in row:
            continue
        fields = list(FIELD.finditer(row))
        if len(fields) != 1 or row.count(b',mc444=') != 1:
            raise ValueError('Expected one complete manual command field')
        field = fields[0]
        result = decode(field[1])
        if record is not None and record != result:
            raise ValueError('Manual command record changed after publication')
        record = result
        copies += 1
        lines[index] = row[:field.start()] + row[field.end():]
    return dict(cpu_cap_and_tsens=cpu, manual=record, manual_copies=copies), b'\r\n'.join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--boot-tag', required=True)
    opts = parser.parse_args()
    try:
        with opts.capture.open('rb') as stream:
            report, _ = inspect(stream.read(WIRE_LIMIT + 1), opts.boot_tag)
    except (ValueError, OSError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
