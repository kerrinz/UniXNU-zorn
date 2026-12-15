// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornSurfaceAudit26.h"
#include <cassert>
#include <cstdio>
#include <thread>
using namespace ZornSurfaceAudit26;
int main() {
    Entry e{};
    e.generation=19;
    Counters c{};
    auto sample = [&](uint32_t g, uint32_t f) { e.observe(c,g,f,7,7,7); };
    sample(19,7);
    e.map(); e.submitted(7,true,true); e.submitted(7,true,true);
    sample(18,7); sample(19,0); sample(19,7);
    e.map(); sample(19,6); e.unmap(); sample(19,8);
    e.unmap(); e.submitted(8,false,false); sample(19,8);
    assert(c.values[Unknown]==2 && c.values[NoImport]==1 && c.values[Older]==1 && c.values[Newer]==1);
    assert(c.values[OneMap]==2 && c.values[ManyMaps]==1 && c.values[Exact]==2);
    assert(c.values[Retired]==1 && c.values[TailEqual]==1 && c.values[Duplicate]==1);
    assert(c.values[UnmatchedImport]==1 && c.values[SeveralTargets]==1);
    e.unmap(); e.map(); sample(19,8); assert(c.values[Unknown]==3);
    e={}; e.generation=20; sample(19,8); sample(20,8);
    assert(c.values[Unknown]==4 && c.values[NoImport]==2);
    Counters concurrent{};
    std::thread writer([&]{ for (unsigned i=1;i<=100000;++i) e.submitted(i,true,true); });
    for (unsigned i=1;i<=100000;++i) e.observe(concurrent,20,i,i,i,i);
    writer.join();
    uint32_t v[Fields]; concurrent.snapshot(v);
    assert(v[NoImport]+v[Older]+v[Newer]+v[Exact]==100000);
    assert(v[Exact]==v[Retired] && v[Exact]==v[UnmatchedImport] && v[Exact]==v[SeveralTargets]);
    puts("PASS surface publication, SID reuse, CPU aliases, duplicate imports, 100000 concurrent reads");
}
