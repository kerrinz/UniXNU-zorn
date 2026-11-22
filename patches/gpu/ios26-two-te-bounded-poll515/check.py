#!/usr/bin/env python3
"""Check that fine 2-TE polling preserves idle and ownership evidence."""
from pathlib import Path
import subprocess
import sys

source, reference, output = (Path(arg).resolve() for arg in sys.argv[1:])
output.mkdir(exist_ok=False)
text = reference.read_text()


def replace(old, new):
    global text
    if text.count(old) != 1:
        raise ValueError(f'The tested fixture differs at {old!r}')
    text = text.replace(old, new)


replace('        const auto now = wire.nowUs();',
        '        const auto now = wire.nowUs();\n        ClockedWire::waiting = &wire;')
replace('            nullptr, nullptr, nullptr, &fault, scenario == 4 ? nullptr : &window);',
        '            nullptr, nullptr, ClockedWire::delayCompletion, &fault, scenario == 4 ? nullptr : &window);')
replace('        assert(report[T::DsiUs] == 9001 && wire.sourceWrites == 2);',
        '''        ClockedWire::waiting = nullptr;
        assert(report[T::DsiUs] == (scenario == 4 ? 9001u : 8501u) && wire.sourceWrites == 2);
        assert(bool(wire.fine) == (scenario != 4) && report[T::Polls] <= 100);''')
# The 100-poll budget can expire before the absolute timer on a busy controller.
# The legacy mock assumes every fine delay passes both checks, including Done.
fixture = output/'bounded-poll.cpp'
fixture.write_text(text)
binary = output/'check'
subprocess.run(('/usr/bin/clang++', '-std=c++17', '-O1', '-Wno-return-type', '-fsanitize=address,undefined',
                '-I', str(source), str(fixture), '-o', str(binary)), check=True)
subprocess.run((binary,), check=True)
