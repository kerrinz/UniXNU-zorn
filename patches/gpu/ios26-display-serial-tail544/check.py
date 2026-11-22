"""Replay the production CDC tail scheduler and native writer grant."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys

src, work, prior = (Path(arg).resolve() for arg in sys.argv[1:])
work.mkdir(parents=True, exist_ok=True)
def run(name, code):
    cpp = work/(name+'.cpp')
    cpp.write_text(code)
    binary = work/name
    subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',src,cpp,'-o',binary],check=True)
    subprocess.run([binary],check=True,timeout=10)

source = (src/'ZornUfsOwner26.cpp').read_text()
interval = source[source.index('extern "C" unsigned zorn26_cdc_interval262(void *context){'):source.index('static unsigned zornCallbackEmitted222;')]
defer = source[source.index('static bool zorn_cdc_defer_display_summary507'):source.index('static unsigned zorn_gpu_serial_next265')]
run('tail', '''#include <cassert>
#include <cstdint>
struct { unsigned wire,normal,offset; } zornSerialMux265;
enum class Dummy {};
struct ZornSerialShot265 { enum {Bytes=20048}; };
bool idle,shot;
bool zorn_serial_idle265(void*){return idle;}
bool zorn26_serial_shot_ready265(){return shot;}
''' + interval + defer + '''
int main() {
    for (unsigned n=0;n<=30;n++) for (unsigned w=n;w<=38;w++)
        for (int flags=0;flags<8;flags++) {
            idle=flags&1; shot=flags&2;
            bool remaining=!(flags&4);
            zornSerialMux265={w,n,remaining?0u:20048u};
            unsigned expected=idle ? ((n>=28 && w<38)?1:(shot&&remaining?3:9)):3;
            assert(zorn26_cdc_interval262(nullptr)==expected);
        }
    assert(zorn_cdc_defer_display_summary507(true,28,293999999,true,true,false));
    assert(!zorn_cdc_defer_display_summary507(true,28,294000000,false,false,false));
    assert(!zorn_cdc_defer_display_summary507(true,29,289000000,true,true,true));
}
''')
pin=json.loads(prior.read_bytes())['native_writer_fixture']
raw=Path(pin['path']).read_bytes()
assert hashlib.sha256(raw).hexdigest()==pin['sha256']
stub=raw.decode()
scene=(src/'ZornUiSceneService269.cpp').read_text()
begin='        const uint64_t activeDeadlineUs'; stop='        out[R::Status] = R::WriterUnavailable;'
stub=stub[:stub.index(begin)]+scene[scene.index(begin):scene.index(stop,scene.index(begin))]+stub[stub.index('        const bool retained=native'):]
old='granted.autoCadence508[4]>280000000-1000000 && granted.autoCadence508[5]<285000000'
assert old in stub
run('native-writer',stub.replace(old,'granted.autoCadence508[4]>286000000 && granted.autoCadence508[5]<292000000'))
