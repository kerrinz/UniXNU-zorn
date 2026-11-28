#!/usr/bin/env python3
"""Run the retained Data synchronization methods from an actual board build."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('ramblock', type=Path, help='source/ramblock of the linked candidate')
    args = parser.parse_args()
    source = args.ramblock.resolve(strict=True)
    driver = (source / 'NativeRamBlock.cpp').read_text()
    start = '  IOReturn doSynchronizeCache() override {'
    end = '  IOReturn getWriteCacheState('
    if driver.count(start) != 1 or driver.count(end) != 1:
        raise ValueError('Cannot identify the native synchronization methods')
    methods = driver[driver.index(start):driver.index(end, driver.index(start))]
    if methods.count('  IOReturn doSynchronize(') != 1:
        raise ValueError('Missing range/barrier method')
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        (work / 'synchronize.inc').write_text(methods)
        binary = work / 'check-barrier'
        subprocess.run(['xcrun', 'clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-I', str(source), '-I', str(work), Path(__file__).with_suffix('.cpp'),
                        '-o', binary], check=True, timeout=60)
        return subprocess.run([binary], timeout=45).returncode


if __name__ == '__main__':
    raise SystemExit(main())
