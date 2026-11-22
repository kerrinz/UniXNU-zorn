"""Exercise the production CP observation and RGB selection with synthetic clocks."""
from pathlib import Path
import subprocess
import sys

source, work, headers = map(Path, sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
issuer = (source / 'ZornGen7HostRing26.cpp').read_text()
fb = (source / 'MiniIOMobileFramebuffer.cpp').read_text()

def section(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]

code = '''#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>
#include "ZornRuntimeDisplayFrame341.h"
#include "ZornScanoutPhase349.h"
namespace RuntimeFrame341=ZornRuntimeDisplayFrame341;
constexpr unsigned ZORN_SCANOUT_STRIDE=5760;
uint64_t now;
uint64_t mach_absolute_time(){return now;}
uint64_t micros(uint64_t t){return t;}
uint64_t nativeNow(void*){return now;}
bool zorn26_native_writer_ready527(void*){return true;}
'''
code += section(issuer, 'uint64_t observedFence561', 'ZornPresentWake384::Event')
code += 'void saw(uint32_t value,uint64_t fence){\n'
code += section(issuer,'        if (value && value == fence','        pendingFence553.afterRead') + '}\n'
code += section(issuer,'extern "C" void zorn26_watch_fences561','void ZornGen7HostRing26::awaitApplicationLatest')
code += section(fb,'namespace {\nstruct NativeScan535','extern "C" void zorn26_with_native_writer527')
code += '''
int main(){
    uint32_t scan=5, out[8]{};
    std::vector<uint32_t> pixels(1440*3200);
    auto read=[](void *p,uint32_t &s){s=*static_cast<uint32_t*>(p);return true;};
    now=1; saw(2,2); assert(!zorn26_observed_fence_us561(2));
    zorn26_begin_native_scan535(&scan,read,100);
    now=20010000;
    auto frame=[&](uint32_t f,uint32_t seen,uint32_t queue,uint32_t readable,bool observe=true){
        if(observe){now=seen; saw(f,f); ++now; saw(f,f); assert(zorn26_observed_fence_us561(f)==seen);}
        ZornSwapPhases349 phase{};phase.queued=queue;phase.gpu=true;phase.cacheStart=readable;
        now=readable+200;pixels[200*1440+90]=f;
        auto *p=reinterpret_cast<uint8_t*>(pixels.data());
        nativeScan535.sample(nullptr,p,true,f+90,f,&phase);
        scan+=2;now+=100;nativeScan535.sample(nullptr,p,false);
    };
    auto base=uint32_t(now);
    frame(2,base,base,base+200);
    frame(3,base+400,base+1000,base+1100); // only 100 us after admission
    frame(4,base+1700,base+1500,base+2000);
    saw(37,36);assert(!zorn26_observed_fence_us561(37));
    frame(5,0,base+2500,base+2900,false);
    saw(36,36);saw(4,4);assert(!zorn26_observed_fence_us561(4));
    assert(!zorn26_snapshot_matched561(out));
    zorn26_end_native_scan535();assert(zorn26_snapshot_matched561(out));
    assert(out[0]==2 && out[1]==94 && out[2]==4 && out[3]==base+1500 &&
           out[4]==base+1700 && out[5]==base+2000 && out[6]==base+2200 && out[7]==2);
    saw(44,44); assert(!zorn26_observed_fence_us561(44));
}
'''
driver = work / 'frame.cpp'
driver.write_text(code)
binary = work / 'frame'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I',headers,driver,'-o',binary],check=True)
subprocess.run([binary.resolve()],check=True)
