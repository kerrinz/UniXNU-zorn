"""Exercise the grant and active deadline used by the two compiled owners."""
from pathlib import Path
import subprocess
import sys

source, work = [Path(arg).resolve() for arg in sys.argv[1:]]
prev = Path(__file__).resolve().parent.with_name('ios26-active-display-client533')
subprocess.run([sys.executable, '-B', str(prev/'check.py'), str(source), str(work)], check=True)
board = (source/'arc-runtime/ZornDisplayRegisterResources324.inc').read_text()
scene = (source/'ZornUiSceneService269.cpp').read_text()
def between(text, begin, end):
    pos = text.index(begin)
    return text[pos:text.index(end,pos)]
grant = between(board, '            unsigned prearmed = 0, watchdog = 0;', '            zorn26_run_live_scanout348')
deadline = between(scene, '        const uint64_t activeDeadlineUs', '        auto native =')
assert 'deadline, reserve)' in between(scene,'        auto native =','const bool safe = compareOrdinaryCadence524(port, activeDeadlineUs')
assert 'displayRuntimeDeadline341, clientMayOwn,' in board
assert 'owner->setDisplayRegisterResources(false)' in board[board.index('displayRuntimeDeadline341, clientMayOwn,'):]
test = work/'board-owner.cpp'
test.write_text('''#include <cassert>
#include <cstdint>
#include <cstring>
#include "ZornScreenProbeSync401.h"
namespace Sync401 = ZornScreenProbeSync401;
struct DisplayRegisterResources324 { enum class Phase { Held, Released }; Phase phase; };
struct {DisplayRegisterResources324 display_register_resources;} state;
unsigned args[2];
bool PE_parse_boot_argn(const char *name,unsigned *out,unsigned size) {
    assert(size==sizeof(unsigned));
    *out=args[std::strcmp(name,"zorn26_prearmed_recovery")==0 ? 0 : 1];
    return *out!=9;
}
uint64_t bound(uint64_t deadlineNs) {
''' + grant + deadline + '''
    return activeDeadlineUs;
}
int main(){
    for(unsigned held=0;held<2;++held)
    for(unsigned pre : {0u,1u,2u,9u})
    for(unsigned wdt : {0u,1u,2u,9u}){
        state.display_register_resources.phase = held ? DisplayRegisterResources324::Phase::Held :
                                                   DisplayRegisterResources324::Phase::Released;
        args[0]=pre; args[1]=wdt;
        assert(bound(253000000000ull)==(held && pre==1 && wdt==1 ? 285000000ull : 253000000ull));
    }
}
'''.replace('int main()', '#include <initializer_list>\nint main()'))
binary=work/'board-owner'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',str(source),str(test),'-o',str(binary)],check=True)
subprocess.run([str(binary)],check=True)
