#!/usr/bin/env python3
"""Decode K80 on-die temperature samples from one exact iOS 26 boot."""

import argparse
import json
from pathlib import Path
import re

from inspect_ios26_gpu_progress236 import WIRE_LIMIT


LINE = b'K80 GPU PROGRESS '
FIELD = re.compile(rb',th441=([0-9a-f]{16})(?=,|$)')
EXPECTED = {'cpu': 19, 'gpu': 8}
STOP_DECI_C = 800


def reading(word, shift, count, maximum):
    code = (word >> shift) & 0x7ff
    if count > maximum or code > 1900 or (not count and code):
        raise ValueError('TSENS count or temperature out of wire range')
    return dict(valid_sensors=count, total_sensors=maximum, complete=count == maximum,
                hottest_deci_c=code - 400 if count else None)


def inspect(raw, boot_tag):
    if len(raw) > WIRE_LIMIT or not re.fullmatch(r'[0-9a-f]{32}', boot_tag):
        raise ValueError('Invalid boot identity or oversized CDC archive')
    prefix = LINE + boot_tag.encode('ascii') + b' '
    lines = raw.split(b'\r\n')
    pending = 0
    observations = {}
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(LINE):
            break
        if not row.startswith(prefix):
            raise ValueError('TSENS progress belongs to another boot')
        matches = list(FIELD.finditer(row))
        if len(matches) != 1 or row.count(b',th441=') != 1:
            raise ValueError('Expected one complete TSENS field')
        field = matches[0]
        word = int(field[1], 16)
        lines[index] = row[:field.start()] + row[field.end():]
        sequence = word >> 32
        if not sequence:
            if word or observations:
                raise ValueError('TSENS sampler returned to its pending state')
            pending += 1
            continue
        if observations and sequence < next(reversed(observations)):
            raise ValueError('TSENS sample sequence regressed')
        cpu = reading(word, 0, (word >> 22) & 31, EXPECTED['cpu'])
        gpu = reading(word, 11, (word >> 27) & 31, EXPECTED['gpu'])
        value = dict(sequence=sequence, cpu=cpu, gpu=gpu)
        if observations.setdefault(sequence, value) != value:
            raise ValueError('A published TSENS sample changed')
    values = list(observations.values())
    peaks = {}
    for group in EXPECTED:
        valid = [sample[group]['hottest_deci_c'] for sample in values if sample[group]['valid_sensors']]
        peaks[group] = max(valid, default=None)
    result = dict(boot_tag=boot_tag, pending_progress_frames=pending, samples=values,
                  stop_deci_c=STOP_DECI_C, peak_deci_c=peaks,
                  complete_samples=sum(all(sample[group]['complete'] for group in EXPECTED) for sample in values),
                  above_or_at_stop=any(peak is not None and peak >= STOP_DECI_C for peak in peaks.values()))
    return result, b'\r\n'.join(lines)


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
