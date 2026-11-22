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
    assert(!zorn26_snapshot_native_scan535(out));
    zorn26_begin_native_scan535(&stamp,read,100);
    auto take=[&](bool after){nativeScan535.sample(nullptr,rgb,after);};
    take(true);assert(!nativeScan535.pending);
    now=20000100;
    take(true);stamp=0;take(false); // wrap, two controller boundaries
    pixels[200*1440+90]=0xff000000;take(true);stamp+=2;take(false);
    pixels[200*1440+90]=7;take(true);stamp+=2;take(false);
    take(true);stamp+=1;take(false); // only one boundary
    take(true);pixels[200*1440+90]=5;stamp+=2;take(false);
    take(true);stamp-=100;take(false); // counter reset
    take(true);ready=false;take(false);ready=true;take(true);
    zorn26_end_native_scan535();
    assert(!nativeScan535.read && !nativeScan535.cookie && zorn26_snapshot_native_scan535(out));
    assert(out[2]==7 && out[3]==2 && out[4]==3 && out[5]==1 && out[6]==1 && out[7]==1 && out[9]==6);
}
''')
binary=work/'native-scan'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',src,test,'-o',binary],check=True)
subprocess.run([binary],check=True)
