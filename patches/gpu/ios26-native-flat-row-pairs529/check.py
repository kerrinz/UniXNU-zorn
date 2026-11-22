"""Exercise the actual native filtered-row helpers with clipped, nonuniform and flat row pairs."""
from pathlib import Path
import subprocess
import sys

parent, candidate, work = map(Path, sys.argv[1:])
work.mkdir(parents=True,exist_ok=True)
def helpers(file, ns):
    text = file.read_text()
    def segment(begin,end):
        start=text.index(begin)
        return text[start:text.index(end,start)]
    blend = segment('static inline uint32_t\nblend(', '// The scanout alias needs')
    functions = blend.replace('#if defined(ZORN_IOS26)','') + segment('static inline void\nfillFlatSpan(', '/*\n * Where the middle').split('#endif')[0]
    extra = ',weight' if ns=='updated' else ''
    return 'namespace '+ns+' {\n'+functions+'''
void render(const uint32_t *top,const uint32_t *bottom,uint32_t width,uint32_t weight,
            uint32_t *columns,uint16_t *weights,uint32_t *out,uint32_t n,uint32_t *mixed) {
    const uint32_t prefix = n >= 64 ? renderSharedFlatPrefix(top,bottom,columns,weights,out,n'''+extra+''') : 0;
    if (prefix==n) return;
    blendVerticalRows(top,bottom,mixed,columns[prefix],std::min(width-1,columns[n-1]+1),weight);
    renderFilteredSpan(mixed,columns+prefix,weights+prefix,out+prefix,n-prefix);
}
}
'''
fixture=Path(__file__).with_name('check.cpp.in').read_text()
q=work/'filter.cpp'
q.write_text(fixture.replace('/* NATIVE HELPERS */',helpers(parent,'original')+helpers(candidate,'updated')))
for config,flags in [('checked',['-O1','-fsanitize=address,undefined']),('timed',['-O2','-mno-implicit-float'])]:
    binary=work/config
    subprocess.run(['clang++','-std=c++17','-fno-strict-aliasing',*flags,q,'-o',binary],check=True)
    subprocess.run([binary,config],check=True)

# The historical full-screen fixture predates the logical scanout owner. Supply
# its real header so the current drawRows translation unit has the same types.
import tempfile
historical = Path(__file__).resolve().parents[1]/'ios26-vertical-pixel-pairs416'
driver = (historical/'check.py').read_text()
driver = driver.replace('HERE = Path(__file__).resolve().parent', f'HERE = Path({str(historical)!r})', 1)
key = "    sample = (HERE.with_name("
assert driver.count(key)==1
driver = driver.replace(key, '''    fixture = fixture.replace('namespace {', '#include "ZornLogicalScanout480.h"\\n#include "ZornGopLiveSession348.h"\\nnamespace Live348 = ZornGopLiveSession348;\\nnamespace {', 1)
''' + key)
with tempfile.TemporaryDirectory() as directory:
    runner = Path(directory)/'full.py'
    runner.write_text(driver)
    subprocess.run([sys.executable,'-B',runner,'--previous',parent.parent,'--source',candidate.parent,
                    '--out',work/'full'],check=True)
