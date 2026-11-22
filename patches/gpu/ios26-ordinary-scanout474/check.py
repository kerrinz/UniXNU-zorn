#!/usr/bin/env python3
"""Exercise the exact ordinary presenter and display window qualification."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess


FIXTURE = r"""
#include <cassert>
#include <cstdint>
#include "qualification.inc"

int main()
{
    uint32_t copied[16]{2, 1638, 2319, 2, 2319, 2319, 1, 1670,
                        1, 1, 1, 1637, 1638, 1125, 2436, 2319};
    assert(ordinaryCopy474(copied) == 1638);
    for (auto field : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u,
                       11u, 12u, 13u, 14u, 15u}) {
        const auto value = copied[field];
        copied[field] = 0;
        assert(ordinaryCopy474(copied) == 0);
        copied[field] = value;
    }
    copied[15] = 2320;
    assert(ordinaryCopy474(copied) == 0);
    copied[15] = 2318;
    assert(ordinaryCopy474(copied) == 0);
    copied[15] = 2319;
    copied[13] = 1440;
    copied[14] = 3200;
    assert(ordinaryCopy474(copied) == 0);
    assert(ordinaryWindow474(1, 100, 200, 100));
    assert(!ordinaryWindow474(0, 100, 200, 100));
    assert(!ordinaryWindow474(2, 100, 200, 100));
    assert(!ordinaryWindow474(1, 101, 200, 100));
    assert(!ordinaryWindow474(1, 200, 200, 1));
    assert(!ordinaryWindow474(1, UINT64_MAX, 200, 1));
}
"""


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True)
    native = args.source.read_text()
    start = native.index('uint32_t ordinaryCopy474(')
    end = native.index('uint32_t ordinaryCopySnapshot474()', start)
    qualification = args.output / 'qualification.inc'
    qualification.write_text(native[start:end])
    fixture = args.output / 'check.cpp'
    fixture.write_text('#include <initializer_list>\n' + FIXTURE)
    binary = args.output / 'check'
    command = ['xcrun', 'clang++', '-std=c++17', '-g', '-O1', '-Wall', '-Wextra',
               '-Werror', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
               str(fixture), '-o', str(binary)]
    subprocess.run(command, check=True, timeout=30)
    subprocess.run([str(binary.resolve())], check=True, timeout=10)
    (args.output / 'result.json').write_text(json.dumps(dict(
        passed=True, command=command,
        inputs={str(path): digest(path) for path in (args.source, qualification, fixture, Path(__file__))},
    ), indent=2) + '\n')
    print('PASS v474 ordinary compositor qualification and deadline')


if __name__ == '__main__':
    main()
