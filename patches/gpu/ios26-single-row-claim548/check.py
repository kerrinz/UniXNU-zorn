"""Check production single-claim selection, bounds and ordered layer accounting."""
from pathlib import Path
import subprocess
import sys

src,work = (Path(arg).resolve() for arg in sys.argv[1:])
work.mkdir(exist_ok=True,parents=True)
source=(src/'MiniIOMobileFramebuffer.cpp').read_text()
first=source.index('    // One ordinary claim cannot be divided')
end=source.index('    // Both live and ordinary GOP copies',first)
part=source[first:end]
counter=source[source.index('static uint32_t singleClaimLayers548;'):source.index('static ZornPresentWake384::Event ordinaryCopyEvent541;')]
assert source.index('job.visibleRowEnd = cy1;') < first < source.index('fZornRowClaims355.reset(cy0, cy1);')
cpp=work/'claim.cpp'
cpp.write_text('''#include <cassert>
#include "ZornGopLiveSession348.h"
namespace Live348 = ZornGopLiveSession348;
''' + counter + '''
struct Framebuffer {
    int fThreads=3, first=-1, last=-1;
    bool fZornLiveScanout348=false, fDiff=false;
    unsigned scratch[1]{}, *fBlendRow=scratch;
    void drawRows(int *job,int a,int b,unsigned *row) {
        assert(*job==19 && row==scratch && first==-1);
        first=a;last=b;
    }
    bool dispatch(int cy0,int cy1) {
        int job=19;
''' + part + '''
        return false;
    }
};
int main() {
    for(int flags=0;flags<8;++flags) for(int rows : {1,127,128,129,256,3200}) {
        Framebuffer fb;
        fb.fThreads=flags&1 ? 3 : 1;
        fb.fDiff=flags&2;
        fb.fZornLiveScanout348=flags&4;
        auto initial=zorn26_single_claim_layers548();
        Live348::RowClaims claims;
        claims.reset(11,11+rows);
        int count=0,first,last,next=11;
        while(claims.take(first,last)) {assert(first==next); next=last; ++count;}
        bool expected=count==1 && fb.fThreads>1 && !fb.fDiff && !fb.fZornLiveScanout348;
        assert(fb.dispatch(11,11+rows)==expected);
        assert(zorn26_single_claim_layers548()-initial==unsigned(expected));
        assert(expected ? fb.first==11 && fb.last==next : fb.first==-1);
    }
}
''')
binary=work/'claim'
subprocess.run(['clang++','-std=c++17','-include','initializer_list','-fsanitize=undefined,address','-I',src,cpp,'-o',binary],check=True)
subprocess.run([binary],check=True)
