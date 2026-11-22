"""Check ScreenProbe publication by exercising the native cadence transaction."""
from pathlib import Path
import subprocess
import sys

parent, source, work = (Path(x).resolve() for x in sys.argv[1:])
here = Path(__file__).resolve().parent
subprocess.run([sys.executable,'-B',here.parent/'ios26-native-front-first527/check.py',parent,work],check=True)
scene = (source/'ZornUiSceneService269.cpp').read_text()
fixture = (work/'ordinary-native.cpp').read_text()
start = 'template<class Port, class Wait, class Copy, class OwnsFront>'
fixture = (
    fixture[:fixture.index(start)] + scene[scene.index(start):scene.index('struct TwoTeLive510')] +
    fixture[fixture.index('#include <cstring>'):])
begin, end = '        auto native =', '        out[R::Status] = R::WriterUnavailable;'
fixture = fixture[:fixture.index(begin)] + scene[scene.index(begin):scene.index(end,scene.index(begin))]+fixture[fixture.index('        return native(&writer);'):]
fixture = fixture.replace('struct Trial {','''#include "ZornScreenProbeSync401.h"
namespace Sync401 = ZornScreenProbeSync401;
Sync401::Plan scanoutPlan401{};
uint32_t scanoutPlanPublished401=0;
uint8_t kZornPlatformRecordTrial[16]={9};
enum {ZornScreenDisplayPlanPublished449=1};
void screenDisplayStage449(unsigned stage){assert(stage==1);}
struct Trial {''')
fixture = fixture.replace('    Trial closed;', '''    assert(!scanoutPlanPublished401);
    Trial longRun; longRun.deadline=225000000; longRun.deadlineNs=longRun.deadline*1000;
    Writer longWriter{&longRun.port};
    assert(!longRun.run(longWriter) && longRun.autoCadencePublished508 && scanoutPlanPublished401);
    assert(scanoutPlan401.plannedUs == longRun.autoCadence508[4]+Sync401::LeadUs);
    assert(scanoutPlan401.plannedUs+14000000 <= longRun.autoCadence508[5]);
    assert(!memcmp(scanoutPlan401.bootTag,kZornPlatformRecordTrial,16));
    Trial closed;''')
test=work/'native-window.cpp'; test.write_text(fixture)
binary=work/'native-window'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',source,test,'-o',binary],check=True)
subprocess.run([binary],check=True)
