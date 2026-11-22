"""Check the actual packed blend against independent per-channel arithmetic."""
import subprocess
import sys
from pathlib import Path

src, work = map(Path, sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
text = (src/'MiniIOMobileFramebuffer.cpp').read_text()
start = text.index('static inline uint32_t\nblend(')
end = text.index('\n}', start) + 2
test = work/'blend.cpp'
test.write_text('#include <cstdint>\n#include <cassert>\n' + text[start:end] + '''
int main() {
    for (uint32_t x=0; x<256; ++x) {
        for (uint32_t y=0; y<256; ++y) {
            // Exercise opposite slopes, extremes, and distinct alpha.
            const uint32_t a=x | ((255-x)<<8) | (y<<16) | ((x^y)<<24);
            const uint32_t b=y | ((255-y)<<8) | (x<<16) | ((255-(x^y))<<24);
            for (uint32_t w=0; w<256; ++w) {
                uint32_t expected=0;
                for (unsigned shift=0; shift<32; shift+=8) {
                    const uint32_t left=(a>>shift)&255, right=(b>>shift)&255;
                    expected |= ((left*(256-w)+right*w)/256)<<shift;
                }
                assert(blend(a,b,w)==expected);
            }
        }
    }
}
''')
binary = work/'blend-test'
subprocess.run(['clang++','-std=c++17','-O2','-DZORN_IOS26=1','-fsanitize=undefined,address',
                '-fno-sanitize-recover=all',test,'-o',binary],check=True)
subprocess.run([binary],check=True)
