// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "manual-port.inc"
#include "ZornSustainedScanout400.h"
#include "busy-aggregate.inc"

struct PhasePort : Port {
    C::TearPhase expected = C::TearPhase::Unknown;
    unsigned tearReads = 0;

    bool readIntf(uint32_t offset, uint32_t &value)
    {
        if (offset != C::TearReadCounter499) return Port::readIntf(offset, value);
        ++tearReads;
        if (expected == C::TearPhase::Unknown) return false;
        const auto advance = expected == C::TearPhase::BeforeBusy ? tearReads > 1
            : expected == C::TearPhase::AfterBusy ? tearReads > 2 : false;
        const auto frame = uint16_t(0xffff + unsigned(advance)
            + (expected == C::TearPhase::Ambiguous && tearReads == 3 ? 2 : 0));
        value = uint32_t(frame) << 16 | (125 + tearReads);
        return true;
    }
};

int main()
{
    DsiBusyTiming498 aggregate;
    for (unsigned phase = 0; phase != 5; ++phase) {
        PhasePort port;
        port.expected = C::TearPhase(phase);
        M::Ownership buffers;
        uint32_t report[C::Words]{};
        assert(M::present(port, buffers, 1, 1, Back, 1, 1, 100000, report));
        assert(report[C::Status] == C::TransferObserved && !report[C::Retain]);
        assert(port.tearReads == (phase == 0 ? 1 : 3));
        assert(report[C::TearPhase499] == phase && report[C::BusyUs] == 1);
        assert(buffers.shown().to == Back && buffers.writableAddress() == Front && port.commands == 1);
        aggregate.note(report[C::BusyUs], report[C::BusyReadFailed], report[C::DsiUs], report[C::TearPhase499]);
    }
    assert(aggregate.count == 5 && aggregate.observed == 5 && aggregate.readFailures == 0);
    for (auto phase : aggregate.tearPhases) assert(phase == 1);
    std::puts("PASS v499 TE wrap, before/after busy observation, same frame, ambiguous and unavailable samples");
}
