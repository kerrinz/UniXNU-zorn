#!/usr/bin/env python3
"""Check actual writable space for simultaneous CDC, optical and Recovery capture."""
import argparse
import json
import os
from pathlib import Path
import tempfile

MIB = 1024**2
# Extra probe beyond the existing runner's separate 16 MiB reserve. The
# optical encoder is capped at 8 MiB. Leave space for ordinary host writes
# while the one-shot runner still owns the Recovery reserve.
PROBE_BYTES = 64 * MIB


def check(directory):
    directory = Path(directory).resolve(strict=True)
    with tempfile.TemporaryFile(dir=directory) as probe:
        for _ in range(PROBE_BYTES // MIB):
            block = os.urandom(MIB)
            if probe.write(block) != len(block):
                raise OSError('Short host archive write')
        probe.flush()
        os.fsync(probe.fileno())
        allocation = os.fstat(probe.fileno()).st_blocks * 512
        if allocation < PROBE_BYTES:
            raise OSError('Host archive probe did not allocate real blocks')
    return dict(path=str(directory), written_bytes=PROBE_BYTES, allocated_bytes=allocation)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    print(json.dumps(check(parser.parse_args().directory)))
