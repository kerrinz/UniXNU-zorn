"""Compare actual specialized and ordinary spans for arbitrary start/length and right-edge clamping."""
from pathlib import Path
import subprocess
import sys

source, work = map(Path, sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
fb = (source / 'MiniIOMobileFramebuffer.cpp').read_text()
start = fb.index('static inline uint32_t\nblend(')
blend = fb[start:fb.index('\n}', start)+2]
start = fb.index('static __attribute__((noinline)) void\nrenderFilteredSpan')
span = fb[start:fb.index('\n#endif',start)]
driver = work/'span.cpp'
driver.write_text('#include "ZornPanelSampling383.h"\n#include <cassert>\n#include <vector>\n'
                  + blend + '\n' + span + '''
int main(){
    for (int sourceWidth : {1,1124,1125,1126}) {
        const int width = 1440;
        std::vector<uint32_t> src(sourceWidth),col(width),expected(width);
        std::vector<uint16_t> weights(width);
        uint32_t state=19;
        for(auto &v:src) v=state=1664525*state+1013904223;
        ZornPanelSampling383::Cache cache;
        ZornPanelSampling383::columns(cache,{0,width,0,width,sourceWidth,0,true},col.data(),weights.data());
        renderFilteredSpan(src.data(),col.data(),weights.data(),expected.data(),width);
        for (int x=0;x<width;++x) {
            for (int n : {0,1,31,32,63,64,65,96,127,width-x}) {
                if(n>width-x) continue;
                std::vector<uint32_t> out(n+2,0xdeadbeef);
                renderPanelSpan(src.data(),col.data()+x,weights.data()+x,out.data()+1,n,x,width,sourceWidth);
                for(int i=0;i<n;++i) assert(out[i+1]==expected[x+i]);
                assert(out.front()==0xdeadbeef && out.back()==0xdeadbeef);
            }
        }
    }
}
''')
binary=work/'span'
subprocess.run(['clang++','-std=c++17','-O2','-DZORN_IOS26','-fsanitize=address,undefined',
                '-fno-sanitize-recover=all','-I',source,driver,'-o',binary],check=True)
subprocess.run([binary.resolve()],check=True)
