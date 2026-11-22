#!/usr/bin/env python3
"""Read EPSS vote and effective-frequency snapshots alongside K80 TSENS CDC."""

import argparse
import json
from pathlib import Path
import re
import runpy

from inspect_ios26_gpu_progress236 import WIRE_LIMIT


FIELD = re.compile(rb',ep443=([0-4])/([0-9a-f]{16})(?=,|$)')
STATES = ('pending', 'verified', 'refused_before_write', 'uncertain', 'request_changed')
LIMITS_L = (70, 89, 101, 95)
XO_KHZ = 19200


def inspect(raw, boot_tag):
    if len(raw) > WIRE_LIMIT or not re.fullmatch(r'[0-9a-f]{32}', boot_tag):
        raise ValueError('Invalid boot identity or oversized CDC archive')
    thermal = runpy.run_path(str(Path(__file__).with_name('inspect-ios26-tsens441.py')))
    heat, no_thermal = thermal['inspect'](raw, boot_tag)
    lines = no_thermal.split(b'\r\n')
    samples, previous = [], 0
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(thermal['LINE']):
            break
        matches = list(FIELD.finditer(row))
        if len(matches) != 1 or row.count(b',ep443=') != 1:
            raise ValueError('Expected one complete EPSS snapshot')
        field = matches[0]
        status, raw_value = (int(field[1]), int(field[2], 16))
        if status != 1 and raw_value:
            raise ValueError('Unverified EPSS snapshot carries readings')
        if status != previous and not (previous == 0 or previous == 1 and status == 4):
            raise ValueError('EPSS policy returned to an earlier state')
        previous = status
        if status == 1:
            parts = [(raw_value >> (16 * i)) & 0xffff for i in range(len(LIMITS_L))]
            requests, hardware = [word & 0xff for word in parts], [word >> 8 for word in parts]
            if not all(0 < request <= limit for request, limit in zip(requests, LIMITS_L, strict=True)):
                raise ValueError('Verified EPSS request exceeds the cap or is unavailable')
            samples.append(dict(progress_frame=index, max_request_khz=[req * XO_KHZ for req in requests],
                                domain_state_khz=[rate * XO_KHZ if rate else None for rate in hardware]))
        lines[index] = row[:field.start()] + row[field.end():]
    return dict(thermal=heat, epss_status=STATES[previous], epss_samples=samples,
                ep_request_cap_khz=[limit * XO_KHZ for limit in LIMITS_L]), b'\r\n'.join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--boot-tag', required=True)
    args = parser.parse_args()
    try:
        with args.capture.open('rb') as stream:
            report, _ = inspect(stream.read(WIRE_LIMIT + 1), args.boot_tag)
    except (OSError, ValueError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
