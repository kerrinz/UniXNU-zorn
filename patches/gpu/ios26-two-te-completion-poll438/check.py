#!/usr/bin/env python3
"""Exercise fine completion polling through the qualified two-TE path."""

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
    for name in ('wire-fixture.inc', 'retained.cpp', 'guard.cpp', 'window.cpp'):
        shutil.copyfile(args.retained_fixture/name, args.output/name)
    source = args.retained_fixture/'test.cpp'
    marker = '    std::puts("PASS next-edge re-arm, second refusal, deadline, and no re-arm after an attempted source write");'
    text = source.read_text().replace('int main()', 'int rearmMain()')
    assert text.count(marker) == 1
    (args.output/'rearm.cpp').write_text(text.replace(marker, marker + '\n    return 0;'))

    test = args.output/'test.cpp'
    test.write_text(r'''
#include "rearm.cpp"

int main()
{
    assert(rearmMain() == 0);
    const T::TearArmWindow window{3200, 1866};
    for (bool qualified : {false, true}) {
        FixedPhase wire(sample(17, 4300));
        wire.doneAfterUs = 8001;
        wire.period = T::LiveAutoConfig;
        Ownership buffers;
        uint32_t report[T::Words]{};
        ClockedWire::waiting = &wire;
        const auto now = wire.nowUs();
        assert(ZornScanoutLive348::present(wire, buffers, 1, 17, ZORN_SCANOUT_BACK,
            now - 200, now - 100, report, now + 200000, nullptr, nullptr, T::Mode::Live,
            nullptr, nullptr, ClockedWire::delayCompletion, nullptr, qualified ? &window : nullptr));
        ClockedWire::waiting = nullptr;
        assert(report[T::DsiUs] == (qualified ? 8501u : 9001u));
        assert(bool(wire.fine) == qualified && report[T::FrameDelta] == 1 && !report[T::Retain]);
    }
    std::puts("PASS qualified two-TE observes the same completion 500 us sooner; unqualified path unchanged");
}
''')
    binary = args.output/'test'
    command = ['xcrun','clang++','-std=c++17','-O1','-g','-Wno-return-type','-fsanitize=address,undefined',
               '-fno-sanitize-recover=all','-I',str(args.source),str(test),'-o',str(binary)]
    subprocess.run(command, check=True)
    result = subprocess.check_output([binary.resolve()], text=True)
    (args.output/'result.json').write_text(json.dumps(dict(passed=True, command=command, output=result,
        simulated_two_te_completion_delta_us=500, any_device_access=False, actual_screen_fps_proven=False),
        indent=2)+'\n')
    print(result, end='')


if __name__ == '__main__':
    main()
