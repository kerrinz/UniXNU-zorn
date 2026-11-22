// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornPostAutoRefresh479.h"
#include <cassert>
#include <cstdio>
namespace P = ZornPostAutoRefresh479;
namespace C = ZornDpuCommandTransfer339;
struct Port {
    uint64_t elapsed = 0;
    bool changed = false;
    bool lease() const { return true; }
    uint64_t nowUs() const { return 187000000 + elapsed; }
    void delayMs(unsigned ms) { elapsed += uint64_t(ms) * 1000; }
    bool readIntf(uint32_t off, uint32_t &out) const {
        if (off == C::AutoRefreshConfig) out = changed && elapsed ? 0x3c : P::Inherited;
        else if (off == 0x298) out = elapsed ? 0x00780015 : 0xffff0010;
        else out = elapsed ? 13 : 11;
        return true;
    }
};
int main() {
    Port pass;
    uint32_t row[P::Words]{};
    assert(P::sample(pass, row, [&] { return pass.elapsed ? 234u : 210u; }));
    assert(row[P::EndUs] - row[P::BeginUs] == 1000000);
    assert(row[P::CopiedBefore] == 210 && row[P::CopiedAfter] == 234);
    assert(row[P::InterfaceFrames] == 2 && row[P::MdpFrames] == 2 && row[P::TearFrames] == 121);
    Port bad;
    bad.changed = true;
    assert(!P::sample(bad, row, [] { return 200u; }));
    std::puts("PASS v500 concurrent copy and counter sample, TE wrap and config rejection");
}
