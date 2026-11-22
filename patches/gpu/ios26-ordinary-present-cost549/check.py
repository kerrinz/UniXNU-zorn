from pathlib import Path
import base64
import runpy
import struct
import subprocess
import sys

src,work=(Path(arg).resolve() for arg in sys.argv[1:])
work.mkdir(parents=True,exist_ok=True)
text=(src/'ZornUfsOwner26.cpp').read_text()
window=text[text.index('struct OrdinaryCostWindow549'):text.index('static OrdinaryCostWindow549')]
cpp=work/'cost.cpp'
cpp.write_text('#include <cassert>\n#include <cstdint>\n#include <cstring>\n'+'''
uint32_t data[16]={278,2,150002,0,2}; bool ready=true;
int zorn26_present_cost_snapshot278(uint32_t (&out)[16]){memcpy(out,data,sizeof(data));return ready;}
'''+window+'''
int main() {
    OrdinaryCostWindow549 w;
    w.observe(150003000); assert(!w.count);
    ready=false;w.observe(150002000);assert(!w.count);
    ready=true;data[14]=2;w.observe(150002000);assert(!w.count);
    data[14]=0;w.observe(150002000);assert(w.count==1);
    data[2]+=7999;data[1]+=3;w.observe(150002000);assert(w.count==1);
    ++data[2];w.observe(150002000);assert(w.count==2);
    ++data[1];w.observe(150002000);assert(w.rows[1][1]==5 && w.rows[0][1]==2);
}
''')
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined',cpp,'-o',work/'cost'],check=True)
subprocess.run([work/'cost'],check=True)
inspect=runpy.run_path(str(Path(__file__).with_name('inspect.py')))['inspect']
tag='1'*32
a=[278,2,150002,4,2,0,0,0,0,0,0,2,0,0,0,3];b=a.copy();b[1]=5;b[2]+=8000;b[7]=600;b[8]=400;b[11]=5
def wire():return [f'K80 GPU PROGRESS {tag} seq=0,'.encode()+b'cw549='+base64.b64encode(struct.pack('<32I',*a,*b))]
assert inspect(wire(),tag,150000000,190000000)['copied_frames']==3
for field,value in [(1,2),(2,195000),(8,601),(14,1)]:
    orig=b[field];b[field]=value
    try:inspect(wire(),tag,150000000,190000000)
    except ValueError:pass
    else:raise AssertionError(field)
    b[field]=orig
