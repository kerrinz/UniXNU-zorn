#!/usr/bin/env python3
"""Check the K80 sensor rules against the pinned TSENS decode and CDC parser."""

import argparse
import json
from pathlib import Path
import runpy
import subprocess
import sys


HARNESS = r'''
#include <cassert>
#include <cstdio>
#include "ZornTsens441.h"

namespace Tsens = ZornTsens441;

uint32_t valid(int deci_c)
{
    return (1u<<21) | (uint32_t(deci_c)&0xfff);
}

int main()
{
    static_assert(Tsens::StopDeciC == 800);
    unsigned calls[3]{};
    uint64_t now = 0;
    const auto sample = Tsens::sample([&](unsigned bank, unsigned offset) {
        assert(offset >= 0xa4 && offset <= 0xd8 && !(offset & 3));
        assert(Tsens::Banks[bank].sensors & (1u << ((offset-0xa0)/4)));
        if (bank==2 && offset==0xa8 && !calls[bank]++) return 0u;
        return valid(bank != 2 ? (bank == 1 && offset == 0xa8 ? 653 : -15) :
                     (offset == 0xb4 ? 463 : 440));
    }, [&] { return now; }, [&] { now += 1000; });
    assert(sample.cpu.count == 19 && sample.cpu.hottest == 653);
    assert(sample.gpu.count == 8 && sample.gpu.hottest == 463);
    assert(!sample.hot() && calls[2] == 2);
    std::printf("%016llx\n", static_cast<unsigned long long>(sample.pack(1)));

    now = 0;
    const auto hot = Tsens::sample([](unsigned bank, unsigned offset) {
        return bank==2 && offset==0xc0 ? valid(800) : 0x7ffu;
    }, [&] { return now; }, [&] { now += 1000; });
    assert(hot.cpu.count == 0 && hot.gpu.count == 1 && hot.gpu.hottest == 800 && hot.hot());
    assert(now == Tsens::ReadBudgetUS);
    std::printf("%016llx\n", static_cast<unsigned long long>(hot.pack(2)));

    const auto cold = Tsens::sample([](unsigned, unsigned) { return valid(-400); },
        [&] { return now; }, [&] { now += 1000; });
    assert(cold.cpu.count==19 && cold.gpu.count==8 && !cold.hot());
    std::printf("%016llx\n", static_cast<unsigned long long>(cold.pack(3)));
    const auto malformed = Tsens::sample([](unsigned, unsigned) { return valid(1501); },
        [&] { return now; }, [&] { now += 1000; });
    assert(malformed.cpu.count==0 && malformed.gpu.count==0 && !malformed.hot());
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    test, binary = (args.output / name for name in ('test.cpp', 'test'))
    test.write_text(HARNESS)
    command = ['xcrun', 'clang++', '-std=c++17', '-O1', '-g', '-Wall', '-Werror',
               '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
               '-I', str(args.source), str(test), '-o', str(binary)]
    subprocess.run(command, check=True)
    ok, hot, cold = subprocess.check_output([binary.resolve()]).splitlines()
    scripts = Path(__file__).resolve().parents[3] / 'scripts'
    sys.path.insert(0, str(scripts))
    inspect = runpy.run_path(str(scripts / 'inspect-ios26-tsens441.py'))['inspect']
    tag = 'b' * 32

    def row(word):
        return f'K80 GPU PROGRESS {tag} seq=0'.encode() + b',th441=' + word + b',jl=0\r\n'

    absent = b'0' * 16
    raw = b''.join(row(w) for w in (absent, ok, ok, hot, cold)) + b'raw terminal goes here'
    result, clean = inspect(raw, tag)
    assert b'th441=' not in clean and clean.endswith(b'raw terminal goes here')
    assert result['complete_samples'] == 2 and result['pending_progress_frames'] == 1
    assert result['peak_deci_c'] == dict(cpu=653, gpu=800) and result['above_or_at_stop']
    assert not result['samples'][1]['cpu']['complete'] and result['samples'][1]['cpu']['hottest_deci_c'] is None
    assert result['samples'][2]['cpu']['hottest_deci_c'] == -400

    refused = 0
    for malformed, boot_tag in (
        (raw, 'a' * 32),
        (row(ok) + row(absent), tag),
        (row(hot) + row(ok), tag),
        (row(ok).replace(b',jl=0', b',th441=' + ok), tag),
        (row(ok).replace(ok, b'f' * 16), tag),
    ):
        try:
            inspect(malformed, boot_tag)
        except ValueError:
            refused += 1
        else:
            raise AssertionError('Invalid CDC input passed')
    result = dict(passed=True, refused=refused, command=command, simulated_samples=result,
                  phone_access=False, hardware_temperature_qualified=False)
    (args.output / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print('PASS exact sensor masks, signed decoding, read bound, partial hot trip, and five malformed CDC cases')


if __name__ == '__main__':
    main()
