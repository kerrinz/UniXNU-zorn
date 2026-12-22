// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornScanLease26.h"
#include <cassert>
int main() {
    using namespace ZornScanLease26;
    Access a{};
    assert(!a.acquire(0) && !a.acquire(2) && a.acquire(1));
    assert(!a.acquire(1) && !a.write());
    // A failed CPU write admission records the alias permanently. The
    // display lease must still be dropped before the retry can succeed.
    assert(a.cpu && a.held);
    a.held=false;
    assert(a.write() && !a.acquire(1));
    for (unsigned mask=0;mask<64;++mask) {
        ZornScopedImports26::Scope s{};
        s.present=mask&1; s.writes=(mask>>1)&1; s.unmatched=(mask>>2)&1;
        s.several=mask&8;
        bool owned=mask&16;
        unsigned target=mask&32 ? 4 : 5;
        assert(!conflict(s,owned,target,0));
        assert(conflict(s,owned,target,4)==(!s.present ||
            (s.writes && (s.unmatched || s.several || !owned || target==4))));
        if (s.writes) assert(conflict(s,owned,0,4));
    }
    ZornScopedImports26::Scope clean{};
    clean.present = true;
    clean.writes = true;
    assert(!conflict(clean, true, 6, 4, 5));
    assert(conflict(clean, true, 5, 4, 5));
    assert(conflict(clean, true, 6, 4, UINT32_MAX));
    assert(!conflict(clean, true, 6, 4, 5, 7));
    assert(conflict(clean, true, 7, 4, 5, 7));
    assert(conflict(clean, true, 7, 0, 0, 7));
    assert(conflict(clean, true, 6, 0, 0, UINT32_MAX));
    clean.writes = false;
    assert(!conflict(clean, true, 5, 4, 5));
    assert(!conflict(clean, true, 7, 4, 5, 7));

    int s1, s2;
    auto own = [&](void *p) { return p == &s1 || p == &s2; };
    auto gen = [&](void *p) -> uint32_t { return p == &s1 ? 10 : p == &s2 ? 11 : 0; };
    assert(!conflict(clean,true,5,4,5,UINT32_MAX));
    assert(!conflictAll(clean,own,gen,4,5,UINT32_MAX));
    assert(conflictAll(clean,own,gen,4,UINT32_MAX,UINT32_MAX));
    assert(conflictAll(clean,own,gen,UINT32_MAX,0,0));
    assert(conflictAll({},own,gen,0,0,UINT32_MAX));
    ZornScopedImports26::Scope multi{};
    multi.present = true; multi.writes = 2; multi.first = &s1; multi.several = true;
    multi.written[0] = &s1; multi.written[1] = &s2; multi.writtenCount = 2;
    assert(!conflictAll(multi, own, gen, 4, 5, 7));
    assert(conflictAll(multi, own, gen, 4, 5, UINT32_MAX));
    assert(conflictAll(multi, own, gen, 11, 5, 7));
    assert(conflictAll(multi, own, gen, 4, 10, 7));
    assert(conflictAll(multi, own, gen, 4, 5, 11));
    int foreign;
    multi.written[1] = &foreign;
    assert(conflictAll(multi, own, gen, 4, 5, 7));
    multi.written[1] = &s2;
    multi.overflow = true;
    assert(conflictAll(multi, own, gen, 4, 5, 7));
    multi.overflow = false;
    multi.unmatched = 1;
    assert(conflictAll(multi, own, gen, 4, 5, 7));
    multi.unmatched = 0;
    multi.writes = 0;
    assert(!conflictAll(multi, own, gen, 10, 11, 7));
}
