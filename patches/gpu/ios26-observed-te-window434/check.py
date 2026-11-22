#!/usr/bin/env python3
"""Verify the measured TE write window with the native K80 transfer fixture."""

import argparse
import json
from pathlib import Path
import shutil
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('retained_fixture', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    for name in ('wire-fixture.inc', 'retained.cpp'):
        shutil.copyfile(args.retained_fixture/name, args.output/name)
    baseline = (args.retained_fixture/'test.cpp').read_text().replace('int main()', 'int guardMain()')
    anchor = '    std::puts("PASS same epoch, advancing and wrapped TE, late IRQ, long sample and read refusal");'
    assert baseline.count(anchor) == 1
    (args.output/'guard.cpp').write_text(baseline.replace(anchor, anchor + '\n    return 0;'))
    code = r'''
#include "guard.cpp"
#include <initializer_list>
#include <vector>

constexpr uint32_t sample(uint16_t epoch, uint16_t line) {
    return (uint32_t(epoch) << 16) | line;
}

struct TearSamples {
    std::vector<uint32_t> counters;
    uint64_t time = 1000;
    unsigned at = 0;
    bool valid = true;
    uint64_t nowUs() const { return time; }
    bool lease() const { return valid; }
    void delayMs(unsigned ms) { time += ms * 1000; }
    bool readIntf(uint32_t reg, uint32_t &value) {
        if (reg == T::TearCounterInit) {
            value = 3200;
            return true;
        }
        assert(reg == T::TearReadCounter);
        if (at == counters.size()) return false;
        value = counters[at++];
        return true;
    }
};

struct FixedPhase : ClockedWire {
    uint32_t count;
    explicit FixedPhase(uint32_t counter) : ClockedWire(8000), count(counter) {}
    bool readIntf(uint32_t reg, uint32_t &value) {
        if (reg == T::TearReadCounter) {
            value = count;
            return true;
        }
        return ClockedWire::readIntf(reg, value);
    }
};

int main()
{
    assert(guardMain() == 0);
    TearSamples clock{{sample(65535, 6080), sample(0, 3300), sample(0, 6000), sample(1, 3400)}};
    const auto safe = T::measureTearArmWindow(clock, 10000);
    assert(safe.initialLine == 3200 && safe.safeLines == 1400 && clock.at == 4);
    assert(safe.permits(sample(2, 3200)) && safe.permits(sample(2, 4599)));
    assert(!safe.permits(sample(2, 3199)) && !safe.permits(sample(2, 4600)));
    TearSamples missed{{sample(8, 6080), sample(9, 3300), sample(9, 6000), sample(11, 3400),
                        sample(11, 5890), sample(12, 3300)}};
    assert(!T::measureTearArmWindow(missed, 10000).safeLines);
    TearSamples lost{{sample(8, 6000), sample(9, 3200)}};
    assert(!T::measureTearArmWindow(lost, 2000).safeLines && lost.at == 1);
    TearSamples stopped{std::vector<uint32_t>(60, sample(8, 5980))};
    assert(!T::measureTearArmWindow(stopped, 60000).safeLines && stopped.at <= 48);
    for (bool early : {true, false}) {
        FixedPhase wire(sample(20, early ? 4200 : 5700));
        Ownership buffers;
        uint32_t report[T::Words]{}, guard = 0;
        const auto now = wire.nowUs();
        const bool shown = ZornScanoutLive348::present(wire, buffers, 1, 17, ZORN_SCANOUT_BACK,
            now - 200, now - 100, report, now + 200000, &guard, nullptr, T::Mode::Live,
            nullptr, nullptr, nullptr, nullptr, &safe);
        assert(shown == early && wire.sourceWrites == (early ? 2u : 0u));
        if (!early)
            assert(!wire.programmed && guard == T::ArmLatePhase && report[T::Status] == T::ArmFailed &&
                   !report[T::Retain] && !buffers.uncertain());
    }
    std::puts("PASS measured adjacent TE wraps, missed edges, deadline, stalled counter, early write and late refusal");
}
'''
    source = args.output/'test.cpp'
    binary = args.output/'test'
    source.write_text(code)
    command = ['xcrun','clang++','-std=c++17','-O1','-g','-Wno-return-type','-fsanitize=address,undefined',
               '-fno-sanitize-recover=all','-I',str(args.source),str(source),'-o',str(binary)]
    subprocess.run(command, check=True)
    result = subprocess.check_output([binary.resolve()], text=True)
    (args.output/'result.json').write_text(json.dumps(dict(passed=True, command=command, output=result,
        any_device_access=False, physical_fps_verified=False), indent=2)+'\n')
    print(result, end='')


if __name__ == '__main__':
    main()
