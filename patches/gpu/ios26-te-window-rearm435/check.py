#!/usr/bin/env python3
"""Verify one re-arm of an already drawn K80 frame after a late TE refusal."""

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
    for name in ('wire-fixture.inc', 'retained.cpp', 'guard.cpp'):
        shutil.copyfile(args.retained_fixture/name, args.output/name)
    prior = (args.retained_fixture/'test.cpp').read_text().replace('int main()', 'int windowMain()')
    anchor = '    std::puts("PASS measured adjacent TE wraps, missed edges, deadline, stalled counter, early write and late refusal");'
    assert prior.count(anchor) == 1
    (args.output/'window.cpp').write_text(prior.replace(anchor, anchor + '\n    return 0;'))
    code = r'''
#include "window.cpp"

enum class Scenario { EarlyOnNextEdge, TooLateAgain, Deadline, SourceWriteFailure };

struct RearmWire : ClockedWire {
    Scenario scenario;
    unsigned phaseReads = 0;

    explicit RearmWire(Scenario s) : ClockedWire(8000), scenario(s) {
        if (s == Scenario::SourceWriteFailure) test = Case::AfterSourceFailure;
    }
    bool readIntf(uint32_t reg, uint32_t &value) {
        if (reg != T::TearReadCounter) return ClockedWire::readIntf(reg, value);
        ++phaseReads;
        const bool initialLate = scenario != Scenario::SourceWriteFailure && phaseReads <= 3;
        const bool lateAgain = scenario == Scenario::TooLateAgain && phaseReads >= 5;
        value = sample((phaseReads <= 3) ? 9 : 10, (initialLate || lateAgain) ? 5500 : 3650);
        return true;
    }
};

int main()
{
    assert(windowMain() == 0);
    const T::TearArmWindow window{3200, 1500};
    for (const auto scenario : {Scenario::EarlyOnNextEdge, Scenario::TooLateAgain,
                                Scenario::Deadline, Scenario::SourceWriteFailure}) {
        RearmWire wire(scenario);
        Ownership buffers;
        uint32_t report[T::Words]{}, guard = 0;
        const auto now = wire.nowUs();
        const auto deadline = now + (scenario == Scenario::Deadline ? 1000 : 200000);
        T::TransferFailure failure{};
        const bool shown = ZornScanoutLive348::present(wire, buffers, 1, 17, ZORN_SCANOUT_BACK,
            now - 200, now - 100, report, deadline, &guard, nullptr, T::Mode::Live,
            nullptr, nullptr, nullptr, &failure, &window);
        if (scenario == Scenario::EarlyOnNextEdge) {
            assert(shown && !guard && !failure && wire.sourceWrites == 2 && wire.phaseReads == 6);
        } else if (scenario == Scenario::SourceWriteFailure) {
            assert(!shown && wire.phaseReads == 2 && failure == T::SecondSourceWrite &&
                   wire.sourceWrites == 2 && report[T::Retain] && buffers.uncertain());
        } else {
            assert(!shown && guard == T::ArmLatePhase && !wire.sourceWrites && !wire.programmed &&
                   !report[T::Retain] && !buffers.uncertain());
            assert(wire.phaseReads == (scenario == Scenario::Deadline ? 3u : 6u));
        }
    }
    std::puts("PASS next-edge re-arm, second refusal, deadline, and no re-arm after an attempted source write");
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
