#!/usr/bin/env python3
"""Run the retained K80 DSI fixture with assertions for the new failure report."""

import argparse
import json
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('reference', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    wire = runpy.run_path(str(REPO/'scripts/check-ios26-dsi-wire-idle375.py'))['FIXTURE']
    (args.output/'wire-fixture.inc').write_text(wire.replace('int main()', 'void retainedWireChecks()')
                                              .replace('"reference-probe.cpp"', json.dumps(str(args.reference.resolve()))))
    baseline = HERE.with_name('ios26-dsi-completion-cadence406')/'check.cpp'
    code = baseline.read_text().replace('    bool shown;','    bool shown;\n    T::TransferFailure failure{};')
    code = code.replace('enable ? ClockedWire::delayCompletion : nullptr);',
                        'enable ? ClockedWire::delayCompletion : nullptr, &failure);')
    code = code.replace('assert(before.shown && after.shown &&',
                        'assert(!before.failure && !after.failure && before.shown && after.shown &&')
    anchor = '        assert(wire.fine==(fault>=2 ? 1u : 0u));'
    assert code.count(anchor) == 1
    code = code.replace(anchor, anchor + '''
        const auto expected = fault < 2 ? T::DoneWithoutLatchedKickoff : fault == 2 ? T::SampleFailed : T::PollGap;
        assert(out.failure == expected);
'''.rstrip())
    anchor = '    std::printf("1000 modeled edges:'
    assert code.count(anchor) == 1
    code = code.replace(anchor, '''
    {
        ClockedWire wire(7501);
        wire.test = Case::AfterSourceFailure;
        Output out(wire, one, true);
        assert(!out.shown && out.report[T::Status] == T::ProgramUncertain && out.report[T::Retain]);
        assert(out.failure == T::SecondSourceWrite && out.buffers.uncertain() && !out.buffers.writableAddress());
        assert(wire.sourceWrites == 2 && wire.programmed == 0);
    }
''' + anchor)
    code = code.replace('    constexpr auto one = T::Mode::LiveOneTe;',
                        '    retainedWireChecks();\n    constexpr auto one = T::Mode::LiveOneTe;')
    source = args.output/'test.cpp'
    binary = args.output/'test'
    source.write_text(code)
    subprocess.run(['xcrun','clang++','-std=c++17','-g','-O1','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-I',str(args.source),str(source),'-o',str(binary)], check=True)
    subprocess.run([binary.resolve()],check=True)
    print('PASS K80 DSI regressions plus reason classification and buffer retention')


if __name__ == '__main__':
    main()
