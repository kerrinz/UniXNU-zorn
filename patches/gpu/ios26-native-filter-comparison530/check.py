"""Test the exact comparison and publication blocks with a deterministic writer clock."""
from pathlib import Path
import base64
import runpy
import struct
import subprocess
import sys

source, work = map(Path,sys.argv[1:])
work.mkdir(parents=True,exist_ok=True)
fb=(source/'MiniIOMobileFramebuffer.cpp').read_text()
def section(a,b):
    return fb[fb.index(a):fb.index(b,fb.index(a))]
test=work/'scale-owner.cpp'
test.write_text('''#include <cstdint>
#include <cstring>
#include <cassert>
''' +section('static struct {\n    bool active;\n    unsigned layers;', 'static constexpr size_t ZornScaledStageBytes407')+'''
uint64_t tick=100000;
uint64_t mach_absolute_time(){return tick;}
uint64_t zornDisplayUptimeUs348(uint64_t t){return t;}
void layer(bool filter){
    int sx=0,sy=0,sw=1125,sh=2436,cx0=0,cy0=0,cx1=1440,cy1=3200;
    int px0=cx0,py0=cy0,px1=cx1,py1=cy1;
    bool logical=false;
    void *target=nullptr,*fBase=nullptr;
    struct Job {bool sameFlatPrefix=false;} job;
''' +section('        const unsigned layer = scaleTrial530.layers;', '        job.dynamicRows = true;')+'''
    tick += job.sameFlatPrefix?40:30;
''' +section('        if (sample) {\n            const uint64_t end', '        if (live && live->sampleAttempt) {\n            namespace Phase')+'''
}
int main(){
    uint32_t result[10]{};
    layer(true);
    zorn26_scale_trial530(true);
    for(unsigned i=0;i<1023;++i){layer(true);layer(false);}
    assert(!zorn26_scale_times530(result));
    zorn26_scale_trial530(false); layer(true);
    assert(!zorn26_scale_times530(result));
    zorn26_scale_trial530(true);layer(true);
    assert(zorn26_scale_times530(result));
    uint32_t frozen[10]; memcpy(frozen,result,sizeof(result));
    for(unsigned i=2;i<10;i+=2) assert(result[i]==128*40 && result[i+1]==128*30);
    layer(true); assert(zorn26_scale_times530(result) && !memcmp(result,frozen,sizeof(result)));
}
''')
binary=work/'scale-owner'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined',test,'-o',binary],check=True)
subprocess.run([binary],check=True)
decode=runpy.run_path(Path(__file__).with_name('inspect.py'))['inspect']
tag='1'*32
row=f'K80 GPU PROGRESS {tag} seq=0,state=3'.encode()
report=b',sc530='+base64.b64encode(struct.pack('<10I',1000,51000,*([5120,3840]*4)))
pair={'two_te':dict(start_us=900,stop_us=55000)}
assert decode([row],tag,pair) is None and decode([row+report],tag,pair)['v529_us_per_layer']==30
for suffix in (report+report,report[:-3],report.replace(b'==',b'AB')):
    try: decode([row+suffix],tag,pair)
    except ValueError: continue
    raise AssertionError('Accepted invalid scaler record')
