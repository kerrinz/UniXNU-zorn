#!/usr/bin/env python3
"""Exercise the actual K80 pre-programming TE guard and retained transfer regressions."""

import argparse
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('retained_fixture', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    inherited = args.retained_fixture
    fixture = (inherited/'wire-fixture.inc').read_text()
    anchor = '        case C::AutoRefreshConfig: value = period; return true;'
    assert fixture.count(anchor) == 1
    fixture = fixture.replace(anchor, anchor + '\n        case T::TearReadCounter: value = 0x20c80; return true;')
    (args.output/'wire-fixture.inc').write_text(fixture)
    (args.output/'retained.cpp').write_text((inherited/'test.cpp').read_text().replace('int main()', 'int retainedMain()')
        .replace('beforeTotal,afterTotal,beforeMax,afterMax);\n}', 'beforeTotal,afterTotal,beforeMax,afterMax);\n    return 0;\n}'))
    code = r'''
#include "retained.cpp"

enum class Fault { SameEpoch, NextEdge, CounterWrap, LateIrq, StalledSampler, Unreadable };

struct ArmWire : ClockedWire {
    Fault fault;
    unsigned epochs = 0, tearReads = 0;

    explicit ArmWire(Fault f) : ClockedWire(8000), fault(f) {}
    bool readIntf(uint32_t reg, uint32_t &value) {
        if (reg != T::TearReadCounter) return ClockedWire::readIntf(reg,value);
        ++epochs;
        if (fault == Fault::Unreadable && epochs == 2) return false;
        if (fault == Fault::StalledSampler && epochs == 2) time += T::ArmSampleBudgetUs + 1;
        if (fault == Fault::CounterWrap) value = epochs == 1 ? 0xffff0c80 : 0xc81;
        else value = ((fault == Fault::NextEdge && epochs == 2) ? 3u : 2u) << 16 | (3200u + epochs);
        return true;
    }
    bool readTear(uint32_t reg, uint32_t &value) {
        if (!ClockedWire::readTear(reg,value)) return false;
        // Initial snapshot and confirmation sample see a clean old epoch.
        // A new kickoff is visible only in the last pre-programming sample.
        if (fault == Fault::LateIrq && reg == T::TearStatus && ++tearReads == 3) value |= T::AutoKickoff;
        return true;
    }
};

int main()
{
    assert(retainedMain() == 0);
    for (const auto fault : {Fault::SameEpoch, Fault::NextEdge, Fault::CounterWrap,
                            Fault::LateIrq, Fault::StalledSampler, Fault::Unreadable}) {
        ArmWire wire(fault);
        Ownership buffers;
        uint32_t report[T::Words]{}, guard = 0;
        const auto now = wire.nowUs();
        const bool shown = ZornScanoutLive348::present(wire, buffers, 1, 17, ZORN_SCANOUT_BACK,
            now - 200, now - 100, report, now + 200000, &guard);
        if (fault == Fault::SameEpoch) {
            assert(shown && !guard && wire.sourceWrites == 2 && report[T::FrameDelta] == 1);
        } else {
            const auto expected = fault == Fault::Unreadable ? T::ArmRead :
                fault == Fault::StalledSampler ? T::ArmSamplingGap : T::ArmTearAdvanced;
            assert(!shown && guard == expected && report[T::Status] == T::ArmFailed);
            assert(!wire.sourceWrites && !wire.programmed && !report[T::Retain] && !buffers.uncertain());
        }
        assert(wire.epochs == 2);
    }
    std::puts("PASS same epoch, advancing and wrapped TE, late IRQ, long sample and read refusal");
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
