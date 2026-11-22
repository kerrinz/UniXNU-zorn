// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornQseedRoundTrip.h"
#include "ZornQseedTrace477.h"
#include "inherited.inc"
#include <cassert>

namespace D = ZornQseedTrace477;
namespace Q = ZornQseedRoundTrip;
namespace C = ZornDpuCommandTransfer339;

struct Port {
    uint32_t storage[ZornDpuHandoff321::ReadExtent / sizeof(uint32_t)]{};
    uint32_t reject = 0;
    bool lease() const { return true; }
    bool writeScale(uint32_t offset, uint32_t value) {
        if (offset == reject) return false;
        storage[offset / 4] = value;
        return true;
    }
    bool readMdp(uint32_t offset, uint32_t &value) const {
        value = storage[offset / 4];
        return true;
    }
};

int main()
{
    Port port;
    uint32_t data[D::Words]{};
    D::Trace trace(port, data);
    Q::Configuration config{};
    assert(ZornQseedScanout::build(inherited, ZORN_SCANOUT_BYTES, config));
    const uint32_t mismatch = config.pipes[0][18].offset;
    const uint32_t wanted = config.pipes[0][18].value;
    const auto program = [&] {
        for (const auto &pipe : config.pipes)
            for (const auto &reg : pipe) assert(trace.writeScale(reg.offset, reg.value));
    };
    trace.begin(ZORN_SCANOUT_BACK);
    program();
    assert(Q::matches(trace, config) && data[D::Failure] == D::None);
    port.storage[mismatch / 4] ^= 1;
    assert(!Q::matches(trace, config));
    assert(data[D::Direction] == 1 && data[D::Failure] == D::BeforeCtl &&
           data[D::Offset] == mismatch && data[D::Expected] == wanted && data[D::Observed] == (wanted ^ 1));
    trace.controller(C::Vig0Source, ZORN_SCANOUT_BACK, false);
    assert(data[D::Failure] == D::BeforeCtl && data[D::Controller] == 0 && data[D::Stores] == D::PairedRegisters);

    trace.begin(ZORN_SCANOUT_FRONT);
    program();
    trace.controller(C::Vig0Source, ZORN_SCANOUT_FRONT, true);
    trace.controller(C::Vig1Source, ZORN_SCANOUT_FRONT, true);
    trace.controller(C::CtlFlush, C::VigFlush, false);
    assert(data[D::Direction] == 2 && data[D::Failure] == D::ControllerWrite && data[D::Controller] == 2);
    assert(data[D::Offset] == C::CtlFlush && data[D::Expected] == C::VigFlush);

    trace.begin(ZORN_SCANOUT_BACK);
    program();
    trace.controller(C::CtlStart, 1, true);
    port.storage[mismatch / 4] ^= 1;
    assert(!Q::matches(trace, config) && data[D::Failure] == D::AfterCtl && data[D::Controller] == 4);

    trace.begin(ZORN_SCANOUT_BACK);
    port.reject = mismatch;
    assert(!trace.writeScale(mismatch, wanted));
    assert(data[D::Failure] == D::ScaleWrite && data[D::Offset] == mismatch && !data[D::Stores]);
}
