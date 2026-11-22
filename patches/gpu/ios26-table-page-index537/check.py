"""Exercise the production page index and provider lookups against the ownership list."""
from pathlib import Path
import subprocess
import sys

src, work = map(Path, sys.argv[1:])
work.mkdir(parents=True,exist_ok=True)
cpp=(src/'ZornGen7SmmuTablePages26.cpp').read_text()
index=cpp[cpp.index('    enum : unsigned { BucketCount'):cpp.index('    Storage(IORecursiveLock')]
find=cpp[cpp.index('volatile uint64_t *ZornGen7SmmuTablePages26::find'):cpp.index('void ZornGen7SmmuTablePages26::free')]
overlaps=cpp[cpp.index('bool ZornGen7SmmuTablePages26::overlaps(uint64_t'):cpp.index('// Only the private process-table factory')]
assert cpp.index('page->owned_bytes=m.ownedBytes();') < cpp.index('s.indexPage(page);') < cpp.index('raw=m.publishForDevice(')
assert cpp.index('s.stopped=true;s.busy=true;s.neverInstalledCreator=nullptr;') < cpp.index('while(s.pages)')
fixture=Path(__file__).with_name('fixture.cpp').read_text()
test=work/'table.cpp'
test.write_text(fixture.replace('// INDEX',index).replace('// LOOKUPS',find+overlaps))
binary=work/'table'
subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-O2',test,'-o',binary],check=True)
subprocess.run([binary],check=True)
