"""Run both production admission loops on a deterministic copy and scheduler timeline."""
from pathlib import Path
import subprocess
import sys

before, after, work = map(Path, sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
def cut(text, start, stop):
    first = text.index(start)
    return text[first:text.index(stop, first)]

fb = (after/'MiniIOMobileFramebuffer.cpp').read_text()
hooks = cut(fb, 'static ZornPresentWake384::Event ordinaryCopyEvent541;', '#include "ZornPresentCost278.h"')
signal = cut(fb, '            if (outcome298.copied && __atomic_load_n(&watchingOrdinaryCopies541',
             '            zornKnownPresent247.complete')
assert fb.index('zornPresentTrace245.publish(outcome298.record);') < fb.index(signal)
stub = Path(__file__).with_name('fixture.cpp').read_text().replace('// HOOKS', hooks).replace('// SIGNAL', signal)
for version, path in [('old',before),('current',after)]:
    scene = (path/'ZornUiSceneService269.cpp').read_text()
    loop = cut(scene, '    uint32_t firstCopy = 0, readyCopy = 0;', '    if (!readyCopy) return;')
    stub = stub.replace('// '+version, 'void '+version+'(bool autonomous) {\n' + loop + '    admitted = readyCopy;\n}')
src = work/'admission.cpp'
src.write_text(stub)
binary = work/'admission'
subprocess.run(['clang++','-std=c++17','-fsanitize=undefined,address','-I',after,src,'-o',binary],check=True)
subprocess.run([binary],check=True,timeout=10)
