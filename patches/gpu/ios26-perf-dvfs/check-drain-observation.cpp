// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornDrainObservation26.h"
#include <atomic>
#include <thread>
#include <cassert>
#include <cstdio>
#include <mutex>
int main() {
    using T = ZornDrainObservation26;
    T obs{};
    std::mutex issuer;
    uint32_t tail = 0;
    std::atomic<unsigned> published{0}, sampled{0}, consumed{0};
    unsigned same=0, advanced=0, failures=0;
    assert(obs.during(1,9,false,[&]{assert(!obs.observe());return -1;})==-1);
    for (unsigned i=0;i<6;i+=2)
        assert(obs.during(i,1,true,[&]{assert(!obs.observe());return 11;})==11);
    assert(obs.during(1,0,true,[&]{assert(!obs.observe());return 0;})==0);
    obs.record(0, 1, 1, 12, 11);
    obs.record(0, 1, 2, 12, 19);
    obs.record(0, 2, 2, 12, 33);
    obs.record(0, 1, 1, 12, uint64_t(UINT32_MAX) + 1);
    std::thread writer([&]{
        for(unsigned n=1;n<=10000;++n) {
            while(consumed.load()!=n-1)std::this_thread::yield();
            std::lock_guard<std::mutex> lock(issuer);
            tail=2*n;
            const int rc=obs.during(1,tail,true,[&]{
                published.store(n);
                while(sampled.load()!=n)std::this_thread::yield();
                return n%5==0?-1:0;
            });
            assert(!obs.observe());
            if(rc)tail=0;
            else if(n%2)++tail;
        }
    });
    for(unsigned n=1;n<=10000;++n) {
        while(published.load()!=n)std::this_thread::yield();
        const uint64_t snapshot=obs.observe();
        assert(T::compare(snapshot,3,2*n)==T::Expired);
        assert(T::compare(snapshot,1,2*n-1)==T::Regressed);
        sampled.store(n);
        std::lock_guard<std::mutex> lock(issuer);
        const auto m=T::compare(snapshot,1,tail);
        obs.record(snapshot,1,1,tail,100);
        same+=m==T::Same;advanced+=m==T::Advanced;failures+=m==T::Failed;
        consumed.store(n);
    }
    writer.join();
    assert(same==4000 && advanced==4000 && failures==2000);
    uint64_t v[T::Groups]{};
    obs.snapshot(v);
    assert(v[T::Absent]==(uint64_t(11)<<32)+1 && v[T::Expired]==(uint64_t(19)<<32)+1);
    assert(v[T::Same]==(uint64_t(400000)<<32)+4000 && v[T::Same]==v[T::Advanced]);
    assert(v[T::Failed]==(uint64_t(200000)<<32)+2000 && !v[T::Regressed]);
    printf("same=%u advanced=%u failed=%u\n",same,advanced,failures);
}
