"""Run the fixed K80 payload builder against the production image layout."""
from pathlib import Path
import subprocess
import sys

staged, output, parent = map(Path, sys.argv[1:])
output.mkdir(parents=True)
source = (staged / 'ZornGen7HostRing26.cpp').read_text()
start = source.index('constexpr unsigned coherencePage')
stop = source.index('bool coherenceCpuViews', start)
plan = source[start:stop].replace('vm_offset_t alias', 'uintptr_t alias')
program = output / 'layout.cpp'
program.write_text(r'''
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cassert>
#include <initializer_list>
#include "K80KnownImage26.h"
#include "GpuHostRing.h"
''' + plan + r'''
int main() {
    alignas(16384) uint8_t before[32768], candidate[32768];
    for (uint64_t iova : {0x10000ull, 0x1200000ull, 0xffff8000ull}) {
        assert(k80KnownImageBuild26(before,sizeof(before),iova));
        std::memcpy(candidate,before,sizeof(before));
        assert(coherenceImagePlan(candidate,iova));
        auto *copy = reinterpret_cast<const uint32_t *>(candidate + coherenceCommand) + HGKI_SELECTED_COMMAND_WORDS;
        assert(copy[0] == hhr_pkt7(0x75,5) && copy[1] == 1024);
        assert(copy[2] == iova + 7 * 4096 && copy[3] == 0);
        assert(copy[4] == iova + 6 * 4096 && copy[5] == 0);
        assert(copy[6] == hhr_pkt7(0x12,0));
        for (unsigned i = 0; i < sizeof(before); ++i)
            if (i < coherenceCommand + HGKI_SELECTED_COMMAND_WORDS*4 ||
                i >= coherenceCommand + (HGKI_SELECTED_COMMAND_WORDS+coherenceCopyWords)*4)
                assert(before[i] == candidate[i]);
    }
    std::memcpy(candidate,before,sizeof(before));
    for (uint64_t invalid : {0ull, 0x1000ull, 0xffffc000ull, UINT64_MAX & ~16383ull})
        assert(!coherenceImagePlan(candidate,invalid));
    assert(!coherenceImagePlan(nullptr,0x10000));
    assert(std::memcmp(before,candidate,sizeof(before)) == 0);
}
''')
host, = (Path(path) for path in (parent/'link.filelist').read_text().splitlines()
         if path.endswith('-ZornGen7HostRing26.cpo'))
paths = host.with_suffix('.d').read_text().split()
def include_directory(name):
    path, = {Path(word) for word in paths if Path(word).name == name}
    return str(path.parent)
binary = output / 'layout'
subprocess.run(['xcrun','clang++','-std=c++17','-O2','-fsanitize=address,undefined',
                '-I', include_directory('K80KnownImage26.h'), '-I', include_directory('GpuHostRing.h'),
                str(program), '-o', str(binary)], check=True)
subprocess.run([binary], check=True)
