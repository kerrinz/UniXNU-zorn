// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornDpuProbe26.h"
#include <cassert>
#include <cstdio>

namespace D = ZornDpuCommandTransfer339;
using namespace ZornSurfaceAudit26;
struct Port {
    unsigned calls=0, reject=0, scans=0;
    bool wrong=false, manual=false;
    bool lease() { return ++calls != reject; }
    bool readIntf(uint32_t offset, uint32_t &v) {
        assert(offset==D::AutoRefreshConfig || offset==D::InterfaceFrames);
        v=offset==D::AutoRefreshConfig ? !manual : ++scans;
        return lease();
    }
    bool readMdp(uint32_t offset, uint32_t &v) {
        switch (offset) {
            case D::Vig0Source: case D::Vig1Source: v=ZORN_SCANOUT_BACK; break;
            case D::Vig0Stride: case D::Vig1Stride: v=ZORN_SCANOUT_STRIDE+(wrong && offset==D::Vig1Stride); break;
            case D::CtlFlush: v=D::VigFlush; break;
            case D::Interrupt2Status: v=D::CtlDone; break;
            default: assert(false);
        }
        return lease();
    }
    bool readDsi(uint32_t offset, uint32_t &v) {
        assert(offset==D::DsiInterrupt || offset==D::DsiHostStatus);
        v=offset==D::DsiInterrupt ? D::DsiDone | D::DsiError : D::DsiMdpBusy;
        return lease();
    }
};
int main()
{
    auto sample=[](Port &p) {
        Counters c{};
        probe(c,p,[](uint32_t value){ return value==1; },ZORN_SCANOUT_BACK,ZORN_SCANOUT_STRIDE);
        return c;
    };
    Port p{};
    auto c=sample(p);
    assert(c.values[Sampled]==1 && !c.values[Unavailable] && !c.values[Mismatch]);
    for (unsigned i=Pending;i<Fields;++i) assert(c.values[i]==1);
    for (unsigned i=1;i<=p.calls;++i) {
        Port failed{0,i};
        auto r=sample(failed);
        assert(r.values[Unavailable]==1 && failed.calls==i);
        for (unsigned j=Sampled;j<Fields;++j) assert(!r.values[j]);
    }
    p.wrong=true; assert(sample(p).values[Mismatch]==1);
    p.manual=true; assert(sample(p).values[Unavailable]==1);
    puts("PASS read-only DPU probe, sticky flags, both leases, scan crossings, route and every missing read");
}
