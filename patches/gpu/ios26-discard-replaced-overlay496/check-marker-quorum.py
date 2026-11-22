#!/usr/bin/env python3
"""Verify marker quorum timing and rejection against synthetic strips."""
from pathlib import Path
import runpy

api = runpy.run_path(Path(__file__).with_name('inspect-marker-quorum.py'))
bracket = api['bracketed_samples']


def wire(frame_id, tag_bits, band):
    data = frame_id | tag_bits << 11
    remainder = band
    for bit in range(17):
        remainder = (remainder >> 1) ^ (3 if ((data >> bit) ^ remainder) & 1 else 0)
    return 1 | data << 1 | remainder << 18


def bitmap(word):
    width = 100
    cells = [(5 + bit * 4, 2) for bit in range(21)]
    frame = bytearray(width * 5)
    for bit, (x, y) in enumerate(cells):
        sample = 240 if word >> bit & 1 else 16
        for row in range(y - 1, y + 2):
            frame[row * width + x - 1:row * width + x + 2] = bytes([sample]) * 3
    return frame, width, cells


tag = 0b110001001000011001
for band in range(3):
    word = wire(34, (tag >> (6 * band)) & 63, band)
    assert api['strip_id'](*bitmap(word), band, tag) == 34
    assert api['strip_id'](*bitmap(word ^ (1 << 3)), band, tag) is None
    assert api['strip_id'](*bitmap(word), band, tag ^ (1 << (6 * band))) is None
    assert api['strip_id'](*bitmap(0), band, tag) is None

observations = list(enumerate([
    (1, 1, None), (2, 2, 2), (3, 3, None), (4, 4, 1), (5, None, 5),
    (6, 6, 6), (7, None, 7), (10, 10, None), (8, 8, 8), (9, 9, None),
]))
strict, expanded, counters = bracket(observations, 20)
assert [value for _, value in strict] == [2, 6, 8]
assert [value for _, value in expanded] == [2, 3, 5, 6, 8]
assert counters == dict(conflicting_strip_samples=1, accepted_two_strip_samples=2,
                        rejected_two_strip_samples=2)
for invalid in ([(0, (5, 5, 5)), (1, (4, 4, 4))], [(0, (21, 21, None))]):
    try:
        bracket(invalid, 20)
    except ValueError:
        pass
    else:
        raise AssertionError('accepted invalid optical evidence')
print('PASS strip contrast, CRC, boot identity, bracket ordering and protected DSI bound')
