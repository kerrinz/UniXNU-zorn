// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornPostAutoRefresh479.h"
#include "ZornSustainedScanout400.h"
#include <cassert>

namespace P = ZornPostAutoRefresh479;
namespace C = ZornDpuCommandTransfer339;
namespace S = ZornSustainedScanout400;

struct Port {
    bool ready = true, changeConfig = false;
    uint64_t time = 146000000;
    unsigned elapsed = 0;

    bool lease() const { return ready; }
    uint64_t nowUs() const { return time; }
    void delayMs(unsigned ms) {
        assert(ms == P::SampleMs);
        elapsed = ms;
        time += ms * 1000u;
    }
    bool readIntf(uint32_t offset, uint32_t &value) const {
        if (offset == C::AutoRefreshConfig) {
            value = changeConfig && elapsed ? 0x3c : P::Inherited;
            return true;
        }
        const auto increment = offset == 0x298 ? 120u : 2u;
        value = 0xffffffffu + (elapsed ? increment : 0);
        return true;
    }
};

int main()
{
    static_assert(S::DurationUs == 36000000 && S::OwnerExtensionMs == 36000);
    S::Summary summary{};
    const auto end = uint64_t(146000000) + S::DurationUs;
    assert(summary.canAttempt(end - 1, end) && !summary.canAttempt(end, end));
    summary.attempts = S::MaxAttempts;
    assert(!summary.canAttempt(end - 1, end));

    uint32_t record[P::Words]{};
    Port regular;
    assert(P::sample(regular, record));
    assert(record[P::Config] == P::Inherited && record[P::EndUs] - record[P::BeginUs] == 1000000);
    assert(record[P::InterfaceFrames] == 2 && record[P::MdpFrames] == 2 && record[P::TearReads] == 120);

    Port clockLost;
    clockLost.ready = false;
    assert(!P::sample(clockLost, record) && !clockLost.elapsed);
    Port changed;
    changed.changeConfig = true;
    assert(!P::sample(changed, record));
    Port expired;
    expired.time = 299000000;
    assert(!P::sample(expired, record));
}
