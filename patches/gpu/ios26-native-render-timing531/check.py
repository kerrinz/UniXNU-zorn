"""Exercise the actual CDC pause block and its one-shot limits on a fake monotonic clock."""
from pathlib import Path
import subprocess
import sys
source,work=map(Path,sys.argv[1:])
work.mkdir(exist_ok=True,parents=True)
s=(source/'ZornUfsOwner26.cpp').read_text()
a=s.index('    if (idle && zornSerialMux265.normal == 17'); b=s.index('    if (idle && !zorn26_serial_shot_ready265())',a)
test=work/'journal-pause.cpp'
test.write_text('''#include <cassert>
#include <cstdint>
struct ZornJournalSnapshot248 { unsigned gaps,exited,published; } journal{};
struct {unsigned normal;} zornSerialMux265{17};
bool shot=false,record=true;
uint64_t stamp=95000000;
enum {ZORN_CDC_PENDING270=55};
bool zorn26_serial_shot_ready265(){return shot;}
uint64_t zornTsensTimeUS441(){return stamp;}
bool zorn26_journal_snapshot248(unsigned,uint8_t*,unsigned,ZornJournalSnapshot248 *out){*out=journal;return record;}
unsigned next(bool idle){
'''+s[a:b]+'''
return 0;
}
int main(){
    assert(!next(false));
    shot=true; assert(!next(true)); shot=false;
    for(auto slot:{16u,18u,28u,29u}){zornSerialMux265.normal=slot; assert(!next(true));}
    zornSerialMux265.normal=17;
    assert(next(true)==55);
    journal.exited=1;assert(!next(true));journal.exited=0;
    journal.gaps=1;assert(!next(true));journal.gaps=0;
    journal.published=1536;assert(!next(true));journal.published=267;
    record=false;stamp+=17999999;assert(next(true)==55);
    ++stamp;assert(!next(true));stamp=130000000;assert(!next(true));
}
'''.replace('for(auto slot:{16u,18u,28u,29u})','unsigned slots[]={16,18,28,29}; for(auto slot:slots)'))
binary=work/'journal-pause'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined',test,'-o',binary],check=True)
subprocess.run([binary],check=True)
