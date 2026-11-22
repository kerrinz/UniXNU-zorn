#!/usr/bin/env python3
"""Test the compiled framebuffer source's logical row copy across all source and destination alignment combinations."""

import argparse
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('framebuffer', type=Path)
parser.add_argument('output', type=Path)
args = parser.parse_args()
source = args.framebuffer.read_text()
function = 'static inline void\ncopyLogicalRow481('
def extract(signature):
    assert source.count(signature) == 1
    start = source.index(signature)
    return source[start:source.index('\n}\n', start) + 3]
assert 'copyLogicalRow481(sourceRow, to + px0, uint32_t(sw));' in source
assert 'job.logical = logical;' in source
test = r"""
int main()
{
    alignas(8) uint32_t target[12]{};
    alignas(8) uint8_t bytes[sizeof(target) + 7]{};
    for (size_t i = 0; i < sizeof(bytes); ++i)
        bytes[i] = uint8_t(i * 43);
    for (unsigned srcOffset = 0; srcOffset < 8; ++srcOffset)
        for (unsigned left = 0; left < 3; ++left)
            for (unsigned count = 0; count <= 7; ++count) {
                for (auto &word : target)
                    word = 0xcafef00d;
                copyLogicalRow481(bytes + srcOffset, target + left, count);
                for (unsigned pos = 0; pos < 12; ++pos) {
                    uint32_t expected = 0xcafef00d;
                    if (left <= pos && pos < left + count)
                        __builtin_memcpy(&expected, bytes + srcOffset + (pos - left) * 4, 4);
                    assert(target[pos] == expected);
                }
            }
    std::puts("PASS exact pair and scalar logical copies for both destination phases and all source offsets");
}
"""
generated = args.output/'logical-row-copy-host.cpp'
executable = args.output/'logical-row-copy-host'
args.output.mkdir(parents=True, exist_ok=True)
generated.write_text('#include <cassert>\n#include <stdint.h>\n#include <cstdio>\n'
                     + extract('static inline void\ncopyFilteredRow(') + extract(function) + test)
subprocess.run(['clang++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                '-fsanitize=address,undefined', str(generated), '-o', str(executable)], check=True)
result = subprocess.check_output([str(executable.resolve())], text=True)
(args.output/'logical-row-copy-host.txt').write_text(result)
print(result, end='')
