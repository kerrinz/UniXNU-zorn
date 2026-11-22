"""Replay the v534 admission and cleanup fixture with the current native writer."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys

src,work,evidence=(Path(v).resolve() for v in sys.argv[1:])
work.mkdir(parents=True,exist_ok=True)
fixture=json.loads(evidence.read_bytes())['native_grant_test_source']
previous=Path(fixture['path']).read_bytes()
assert hashlib.sha256(previous).hexdigest()==fixture['sha256']
s=previous.decode()
scene=(src/'ZornUiSceneService269.cpp').read_text()
start='        const uint64_t activeDeadlineUs'
end='        out[R::Status] = R::WriterUnavailable;'
s=s[:s.index(start)]+scene[scene.index(start):scene.index(end,scene.index(start))]+s[s.index('        return native(&writer);'):]
s=s.replace('struct Trial {','''void *borrowed = nullptr;
bool (*reader)(void *, uint32_t &) = nullptr;
unsigned windows=0;
void zorn26_begin_native_scan535(void *cookie, bool (*read)(void *,uint32_t &),uint32_t) {
    assert(!borrowed && !reader); borrowed=cookie; reader=read; ++windows;
    uint32_t value=0; assert(!reader(borrowed,value)); // inherited configuration
}
void zorn26_end_native_scan535(){
    assert(borrowed && reader); borrowed=nullptr; reader=nullptr;
}
struct Trial {''')
s=s.replace('        return native(&writer);','        const bool retained=native(&writer); assert(!borrowed && !reader); return retained;')
s=s.replace('    assert(!denied.run(dw)', '    const unsigned windowsBeforeDenial=windows;\n    assert(!denied.run(dw)').replace('    Trial closed;', '    assert(windows==windowsBeforeDenial);\n    Trial closed;')
test=work/'native-writer.cpp';test.write_text(s)
binary=work/'native-writer';subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',src,test,'-o',binary],check=True)
subprocess.run([binary],check=True)
