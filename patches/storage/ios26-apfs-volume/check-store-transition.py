#!/usr/bin/env python3
"""Check that a seed-only logical page never stands in for the bytes on physical media."""
from pathlib import Path
import retained_transition as transition
import tempfile


def main():
    page = transition.PAGE
    source = [bytes([i]) * page for i in range(8)]
    target = list(source)
    target[1] = b'A' * page
    target[3] = b'B' * page
    old_bits = bytes([0b00011011])
    new_bits = bytes([0b00101111])
    physical = [v if old_bits[0] & (1 << i) else b'X' * page for i, v in enumerate(source)]
    with tempfile.TemporaryDirectory() as tmp:
        old, new, clone = (Path(tmp) / name for name in ('old', 'new', 'clone'))
        old.write_bytes(b''.join(source))
        new.write_bytes(b''.join(target))
        clone.write_bytes(b''.join(physical))
        with clone.open('r+b', buffering=0) as dest:
            forward, undo = transition.change_masks(old, new, old_bits, new_bits)
            for offset, data in transition.pages(new, forward):
                transition.write_at(dest.fileno(), offset, data)
            assert forward == bytes([0b00101110]) and undo == bytes([0b00001010])
            for i in range(8):
                expected = target[i] if new_bits[0] & (1 << i) else physical[i]
                assert dest.read(page) == expected
            for offset, data in transition.pages(old, undo):
                transition.write_at(dest.fileno(), offset, data)
            dest.seek(0)
            for i in range(8):
                result = dest.read(page)
                if old_bits[0] & (1 << i):
                    assert result == source[i]
        assert old.read_bytes() == b''.join(source) and new.read_bytes() == b''.join(target)
    print('PASS retained, replaced, retired and previously unmapped physical pages; rollback')


if __name__ == '__main__':
    main()
