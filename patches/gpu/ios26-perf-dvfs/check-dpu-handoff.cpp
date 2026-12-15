// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornDpuHandoff26.h"
#include <cassert>
#include <cstdio>
struct Surface { int holds=0; };
struct State {
    bool active=true, uncertain=false;
    Surface *shownSurface=nullptr, *pendingSurface=nullptr;
    int shownSlot=-1, pendingSlot=-1, prevShownSlot=-1;
};
int main()
{
    State s{};
    Surface a{},b{};
    int transfers=0, released=0;
    auto apply=[&](int slot, Surface *next, bool grant, bool confirm) {
        auto *prior=s.shownSurface;
        return ZornDpuHandoff26::flip(s,slot,next,[&](Surface *p){
            assert(!p->holds);
            if (grant) ++p->holds;
            return grant;
        },[&](Surface *p){
            assert(p==prior && p->holds==1 && s.shownSurface==next && !s.pendingSurface);
            --p->holds; ++released;
        },[&]{
            assert(s.pendingSurface==next && s.pendingSlot==slot && next->holds==1);
            assert(prior==s.shownSurface && (!prior || prior->holds==1));
            ++transfers;
            if (!confirm) {s.active=false;s.uncertain=true;}
            return confirm;
        });
    };
    assert(!apply(0,&a,false,true) && transfers==0 && !a.holds);
    for (int i=0; i<10000; ++i) {
        auto *surface=i%2?&b:&a;
        assert(apply(i%2,surface,true,true) && released==i);
        assert(!apply(i%2,surface,true,true) && a.holds+b.holds==1);
    }
    assert(!apply(0,&a,true,false));
    assert(s.pendingSurface==&a && s.shownSurface==&b && s.uncertain && a.holds && b.holds);
    assert(!apply(0,&a,true,true) && released==9999 && transfers==10001);
    puts("PASS 10000 pinned handoffs, no premature SID release and ambiguous flip keeps both holds");
}
