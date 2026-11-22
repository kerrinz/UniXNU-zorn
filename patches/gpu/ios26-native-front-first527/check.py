"""Run the native GOP writer callback against the same cadence register fixture as v526."""
from pathlib import Path
import subprocess
import sys

source, work = (Path(x).resolve() for x in sys.argv[1:])
work.mkdir(exist_ok=True, parents=True)
previous = Path(__file__).resolve().parents[1]/'ios26-ordinary-cadence-owner526/check.py'
subprocess.run([sys.executable, '-B', previous, source, work], check=True)
scene = (source/'ZornUiSceneService269.cpp').read_text()
def region(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]
callback = region(scene, '        auto native =', '        out[R::Status] = R::WriterUnavailable;')
# Exercise the kernel lambda itself. The GOP lock, monotonic clock, publication
# and checked geometry are injected, including loss across a writer sleep.
fixture = (work/'native-cadence-pair.cpp').read_text().split('bool observe(')[0]
code = fixture + '''
#include <cstring>
namespace R { enum { Retain, FinalConfig, Status, Restored }; }
namespace ZornVigMediaGeometry {
enum { Words = 3, Observed = 5 };
template<class Clock, class Read>
int sample(Clock clock, Read read, uint32_t (&out)[Words]) {
    return clock() && read(0, out[1]) && read(1, out[2]) ? Observed : 0;
}
}
struct Board : Port {
    struct Mmio { bool retained = false; void retainControllerMappings(){retained = true;} } mmio;
    unsigned words[2]{1,1};
    bool readMdp(unsigned reg, unsigned &value){value=words[reg]; return true;}
};
struct Writer { Board *board; unsigned waits = 0, loseAt = 0; };
bool zorn26_native_writer_ready527(void *){return true;}
void zorn26_ordinary_writer_delay524(void *writer, unsigned ms){
    auto &w=*static_cast<Writer*>(writer);
    w.board->delayMs(ms);
    if (++w.waits==w.loseAt) ++w.board->words[0];
}
unsigned ordinaryCopySnapshot474(){return 7;}
bool ordinaryWindow474(unsigned pub,uint64_t now,uint64_t deadline,uint64_t reserve){
    return pub==1 && now<deadline && reserve<=deadline-now;
}
uint64_t mach_absolute_time(){return 180000000;}
struct Trial {
    Board port;
    unsigned out[4]{}, autoCadence508[12]{}, autoCadencePublished508=0, publication=1, readyCopy=7;
    uint64_t deadline=190000000, deadlineNs=deadline*1000, reserve=7500000;
    bool run(Writer &writer){
''' + callback + '''
        return native(&writer);
    }
};
int main(){
    Trial normal; Writer w{&normal.port};
    assert(!normal.run(w) && normal.autoCadencePublished508 && normal.out[R::Status]==R::Restored);
    assert(normal.port.config==P::Inherited && !normal.port.mmio.retained);
    Trial before; Writer b{&before.port,0,1};
    assert(!before.run(b) && !before.port.writes && !before.port.mmio.retained);
    Trial after; Writer a{&after.port,0,2};
    assert(after.run(a) && after.port.mmio.retained && after.port.config==P::Comparison);
    Trial closed; closed.publication=2; Writer c{&closed.port};
    assert(!closed.run(c) && !closed.port.writes && !c.waits);
}
'''
test = work/'ordinary-native.cpp'
test.write_text(code)
binary = work/'ordinary-native'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',source,test,'-o',binary],check=True)
subprocess.run([binary],check=True)
