"""Exercise the compiled candidate packet function at the bounded boot limit."""
from pathlib import Path
import subprocess
import sys
import tempfile

source = Path(sys.argv[1])
text = (source / "ZornUfsOwner26.cpp").read_text()
packet = text[text.index("static unsigned cadencePacket571"):text.index("static unsigned zorn_gpu_serial_next265")]
pre = """
#include <cassert>
#include <cstdio>
#include <cstring>
#include "ZornPostAutoRefresh479.h"
#define ZORN_CDC_PENDING270 UINT32_MAX
namespace S = ZornPostAutoRefresh479;
static unsigned published;
static bool ended;
static unsigned long long zornTsensLatest441;
static unsigned zornTsensTimeUS441() { return 295000000; }
static bool zorn26_post_refresh_snapshot479(uint32_t (&)[S::Words]) { return ended; }
static bool zorn26_cadence_sample570(unsigned i, uint32_t (&x)[S::Words]) {
    if (i>=published) return false;
    x[S::Config]=ended && i+1==published ? S::Inherited : 0x80000002;
    x[S::BeginUs]=i*1000000; x[S::EndUs]=(i+1)*1000000;
    x[S::InterfaceFrames]=60; x[S::MdpFrames]=61; x[S::CopiedAfter]=i;
    return true;
}
"""
test = """
int main(){
    unsigned frames=16, seen=0;
    char out[3072];
    for (published=0;published<=300;++published) {
        ended=published==300;
        unsigned bytes=cadencePacket571(out,sizeof(out),frames);
        if (bytes==UINT32_MAX) continue;
        assert(bytes && bytes<sizeof(out) && ++frames<=38);
        for(char *p=out;(p=strstr(p,"K80 CADS571 "));++p) {
            unsigned seq,cfg,b,e,s,m,c;
            assert(sscanf(p,"K80 CADS571 %u %x %u %u %u %u %u",&seq,&cfg,&b,&e,&s,&m,&c)==7);
            assert(seq==seen++ && cfg==(seq==299?S::Inherited:0x80000002));
            assert(b==seq*1000000 && e-b==1000000 && s==60 && m==61 && c==seq);
        }
    }
    assert(seen==300 && frames<=38);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    file = Path(tmp) / "packet.cpp"
    file.write_text(pre + packet + test)
    binary = file.with_suffix("")
    subprocess.run(["clang++","-std=c++17","-fsanitize=address,undefined","-I",str(source),str(file),"-o",str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
