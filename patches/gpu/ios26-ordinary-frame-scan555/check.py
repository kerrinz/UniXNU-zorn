"""Run the native scan state against its production RGB grid and fake counter reads."""
import subprocess
import sys
from pathlib import Path

src, work = [Path(x).resolve() for x in sys.argv[1:]]
work.mkdir(exist_ok=True,parents=True)
code=(src/'MiniIOMobileFramebuffer.cpp').read_text()
a=code.index('namespace {\nstruct NativeScan535')
b=code.index('extern "C" void zorn26_with_native_writer527',a)
test=work/'native-scan.cpp'
test.write_text('''#include <cassert>
#include <cstring>
#include <vector>
#include "ZornRuntimeDisplayFrame341.h"
#include "ZornScanoutPhase349.h"
namespace RuntimeFrame341=ZornRuntimeDisplayFrame341;
constexpr unsigned ZORN_SCANOUT_STRIDE=5760;
uint64_t now=0;
uint64_t mach_absolute_time(){return now;}
uint64_t micros(uint64_t t){return t;}
bool ready=true;
bool zorn26_native_writer_ready527(void*){return ready;}
''' +code[a:b]+'''
int main(){
    uint32_t stamp=0xfffffffe, out[10]{};
    std::vector<uint32_t> pixels(1440*3200);
    auto *rgb=reinterpret_cast<uint8_t *>(pixels.data());
    auto read=[](void *c,uint32_t &v){v=*static_cast<uint32_t*>(c);++now;return true;};
    assert(!zorn26_snapshot_frame555(out));
    zorn26_begin_native_scan535(&stamp,read,100);
    now=20000101;
    ZornSwapPhases349 phase{};
    phase.gpu=true;
    auto pair=[&](uint32_t id,uint32_t delay,uint32_t scans,bool mismatch=false){
        phase.queued=now-10000;
        phase.cacheStart=now-delay;
        pixels[200*1440+90]=id;
        nativeScan535.sample(nullptr,rgb,true,id,100+id,&phase);
        stamp+=scans;
        if(mismatch) ++pixels[200*1440+90];
        nativeScan535.sample(nullptr,rgb,false);
        now+=5000;
    };
    pair(1,100,2); // first qualified copy establishes the RGB baseline
    pair(2,300,2); // eligible, but shorter
    pair(3,700,3);
    pair(4,900,1);
    pair(5,950,2,true);
    phase.gpu=false;
    pair(6,990,2);
    zorn26_end_native_scan535();
    assert(zorn26_snapshot_frame555(out));
    assert(out[0]==2 && out[1]==3 && out[2]==103 && out[5]-out[4]==700);
    assert(out[4]>=out[3] && out[7]-out[6]==3 && out[8]>=out[5]);

}
''')
binary=work/'native-scan'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',src,test,'-o',binary],check=True)
subprocess.run([binary],check=True)
