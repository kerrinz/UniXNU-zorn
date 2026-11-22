#!/usr/bin/env python3
"""Exercise the production manual display admission budget."""
from pathlib import Path
import subprocess
import sys

source, output = (Path(arg).resolve() for arg in sys.argv[1:])
output.mkdir(parents=True, exist_ok=True)
native = (source/'ZornUiSceneService269.cpp').read_text()
begin = native.index('uint64_t ordinaryStart504(')
end = native.index('\nbool ordinaryWindow474', begin)
helper = native[begin:end]
assert native.index('if (deadline > bootLimit) deadline = bootLimit;') < native.index('constexpr uint64_t operationUs')
assert native.index('if (plannedUs != nowUs)') < native.index('ZornScreenDisplayPlanPublished449')
assert native.index('port.delayMs(remainingMs < pollMs') < native.index('ZornScreenDisplayPublicationLive449')
assert native.count('!ordinaryWindow474(__atomic_load_n(') == 3

unit=output/'ordinary-deadline.cpp'
unit.write_text('''#include "ZornScreenProbeSync401.h"
#include "ZornSustainedScanout400.h"
#include <cassert>
#include <cstdio>
namespace Sync401 = ZornScreenProbeSync401;
''' + helper + '''
int main() {
    namespace Display = ZornSustainedScanout400;
    constexpr uint64_t limit = Sync401::BootLimitUs, lead = Sync401::LeadUs;
    constexpr uint64_t budget = Display::DurationUs + Display::WatchReserveUs + 2000000;
    constexpr uint64_t last = limit - budget;
    assert(ordinaryStart504(last - lead, limit, budget) == last);
    assert(ordinaryStart504(last - lead + 1, limit, budget) == last - lead + 1);
    assert(ordinaryStart504(last, limit, budget) == last);
    assert(ordinaryStart504(last + 1, limit, budget) == 0);
    assert(ordinaryStart504(0, limit, budget) == 0);
    assert(ordinaryStart504(limit, limit, budget) == 0);
    assert(ordinaryStart504(limit + 1, limit, budget) == 0);
    std::puts("PASS v504 optional launch lead, immediate admission, restore reserve, expired boot");
}
''')
binary = output/'ordinary-deadline'
subprocess.run(['clang++', '-std=c++17', '-O1', '-fsanitize=address,undefined',
                '-I', str(source), str(unit), '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True)
