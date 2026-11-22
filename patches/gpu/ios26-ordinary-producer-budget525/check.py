"""Compile the linked admission and deadline arithmetic and exercise boundary cases."""
from pathlib import Path
import subprocess
import sys

src, work = map(Path, sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
scene = (src/'ZornUiSceneService269.cpp').read_text()
fb = (src/'MiniIOMobileFramebuffer.cpp').read_text()
start = scene.index('uint64_t ordinaryStart504(')
helper = scene[start:scene.index('\n}', start)+2]
a = scene.index('constexpr uint64_t minimumManualUs')
b = scene.index('uint64_t reserve =', a)
c = scene.index('constexpr uint64_t fullReserveUs')
d = scene.index('if (!plannedUs)', c)
f = fb.index('const auto latest = s.deadline;')
g = fb.index(';', fb.index('tailTicks(diagnosticEnd, latest, tailLimit)', f))
unit = work/'admission.cpp'
unit.write_text('''
#include "ZornSustainedScanout400.h"
#include "ZornScreenProbeSync401.h"
#include <cassert>
namespace Sync401 = ZornScreenProbeSync401;
''' + helper + '''
uint64_t plan(uint64_t nowUs, uint64_t deadlineUs, bool autonomous) {
''' + scene[a:b] + '''const uint64_t scheduleReserveUs = operationUs + 2000000;
''' + scene[c:d] + ''' return plannedUs;
}
uint64_t stop(uint64_t begin, uint64_t latestTick) {
    struct { uint64_t deadline; } s{latestTick};
    const uint64_t diagnosticEnd = begin + 96000000, tailLimit = 24000000;
''' + fb[f:g+1] + '''
    return s.deadline;
}
int main() {
    assert(plan(120000000,245000000,false)==130000000);
    assert(plan(150000000,245000000,false)==150000000);
    assert(!plan(150000000,245000000,true));
    assert(plan(171000000,245000000,false)==171000000);
    assert(!plan(171000001,245000000,false));
    assert(!plan(245000000,245000000,false));
    assert(!plan(245000001,245000000,false));
    assert(stop(150000000,236000000)==236000000);
    assert(stop(100000000,236000000)==220000000);
    assert(stop(150000000,0)==246000000);
}
''')
test = work/'admission'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',src,unit,'-o',test],check=True)
subprocess.run([test.resolve()],check=True)
print('PASS late producer, full launch lead, minimum manual window, hard cap and autonomous budget')
