// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornScopedImports26.h"
#include <cassert>
#include <cstdio>
#include <thread>
#include <initializer_list>
using namespace ZornScopedImports26;
struct Batch {
    uint32_t buffer_count=1, reserved=0;
    uint64_t queue{}, wait{}, ns{};
    struct Ref { uint64_t handle,iova,bytes; } buffers[128]{};
};
static_assert(sizeof(Batch)==3104);
int main() {
    Batch b;
    Scope s{};
    Receipts r{};
    int a,b2;
    auto lookup=[&](uint64_t h,bool write,void *&surface) {
        if (h==17 || (write && h==16)) return false;
        surface=h==4 ? nullptr : h==2 ? &b2 : &a;
        return true;
    };
    auto check=[&]{ return inspect(b,lookup,s); };
    assert(check() && !s.present);
    r.publish(1,s,0); assert(r.lookup(1,3)==Legacy);
    b.reserved=Scoped; assert(check() && s.present);
    r.publish(2,s,0); assert(r.lookup(2,3)==Empty);
    b.reserved=Scoped|2; b.buffers[1]={1,0,3}; b.buffers[2]={16,0,1};
    assert(check() && s.writes==1 && s.first==&a && s.writtenCount==1 && s.written[0]==&a && !s.overflow);
    r.publish(3,s,9); assert(r.lookup(3,9)==Matched && r.lookup(3,10)==Other);
    r.publish(259,s,10); assert(r.lookup(3,9)==Missing && r.lookup(259,10)==Matched);
    r.publish(4,s,UINT32_MAX); assert(r.lookup(4,UINT32_MAX)==Unresolved);
    b.buffers[2]={2,0,3}; assert(check() && s.several && s.writtenCount==2 && s.written[0]==&a && s.written[1]==&b2 && !s.overflow);
    r.publish(5,s,9); assert(r.lookup(5,9)==Multiple);
    b.buffers[2]={3,0,3}; assert(check() && !s.several && s.writtenCount==1 && s.written[0]==&a && !s.overflow);
    b.buffers[2]={4,0,3}; assert(check() && s.unmatched==1);
    r.publish(6,s,9); assert(r.lookup(6,9)==Unresolved);
    int extra[10]{};
    Batch many{};
    auto lookupMany = [&](uint64_t h, bool, void *&surface) {
        if (h == 0 || h > 10) return false;
        surface = &extra[h - 1];
        return true;
    };
    many.buffer_count = 1;
    many.reserved = Scoped | 9;
    for (unsigned k = 0; k < 9; ++k) many.buffers[1 + k] = {k + 1, 0, 3};
    assert(inspect(many, lookupMany, s) && s.several && s.writtenCount == Scope::MaxWritten && s.overflow);
    for (auto bad : {Batch::Ref{1,0,1}, {0,0,3}, {2,1,3}, {2,0,2}, {2,0,5}, {16,0,3}, {17,0,1}}) {
        b.buffers[2]=bad; assert(!check() && !s.present && !s.first);
    }
    b.reserved=1; assert(!check());
    b.reserved=Scoped|128; assert(!check());
    b.buffer_count=128; b.reserved=Scoped; assert(check() && !s.entries);
    b.buffer_count=129; assert(!check()); b.buffer_count=0; assert(!check());
    b.buffer_count=127; b.reserved=Scoped|1; b.buffers[127]={1,0,3}; assert(check());
    // matchedRetired: exact match, intervening Other/Empty from concurrent clients, and negative cases.
    Receipts mr{};
    Scope sMatch{}; b.buffer_count=1; b.reserved=Scoped|1; b.buffers[1]={1,0,3};
    assert([&]{ return inspect(b,lookup,sMatch); }());
    Scope sOther{}; b.buffer_count=1; b.reserved=Scoped|1; b.buffers[1]={2,0,3};
    assert([&]{ return inspect(b,lookup,sOther); }());
    Scope sEmpty{}; b.buffer_count=1; b.reserved=Scoped;
    assert([&]{ return inspect(b,lookup,sEmpty); }());
    Scope sLegacy{}; b.buffer_count=1; b.reserved=0;
    assert([&]{ return inspect(b,lookup,sLegacy); }());
    mr.publish(10, sMatch, 9);
    assert(mr.matchedRetired(10, 10, 9));
    assert(!mr.matchedRetired(10, 9, 9));
    mr.publish(11, sOther, 10);
    mr.publish(12, sEmpty, 0);
    assert(mr.matchedRetired(12, 12, 9));
    assert(mr.matchedRetired(12, 10, 9));
    assert(!mr.matchedRetired(12, 9, 9));
    mr.publish(13, sLegacy, 0);
    assert(!mr.matchedRetired(13, 13, 9));
    assert(!mr.matchedRetired(0, 0, 9));
    assert(!mr.matchedRetired(12, 12, 0));
    assert(!mr.matchedRetired(9, 10, 9));
    assert(!mr.matchedRetired(12, 12, 9, 2));
    assert(mr.matchedRetired(12, 12, 9, 3));
    mr.publish(20, sMatch, 9);
    mr.publish(21, sEmpty, 0); // 22 is Missing
    assert(!mr.matchedRetired(22, 22, 9));
    std::thread writer([&]{for(unsigned i=512;i<100000;++i) r.publish(i,s,i);});
    for(unsigned i=512;i<100000;++i) {
        auto k=r.lookup(i,i);
        assert(k==Missing || k==Matched);
        assert(r.lookup(i,i+1)!=Matched);
    }
    writer.join();
    puts("PASS v1 import suffix, exact generation, overflow, duplicate, stale and raced receipts");
}
