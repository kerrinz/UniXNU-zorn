// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "manual-port.inc"
#include "ZornSustainedScanout400.h"
#include "busy-aggregate.inc"

struct DiagnosticPort : Port {
    bool omitBusy = false, failRead = false;
    unsigned readsDuringTransfer = 0;

    bool readDsi(uint32_t offset, uint32_t &value)
    {
        if (offset == C::DsiHostStatus && start) {
            ++readsDuringTransfer;
            if (failRead) return false;
            if (omitBusy || micros - started < 2000) {
                value = 0;
                return true;
            }
        }
        return Port::readDsi(offset, value);
    }
};

int main()
{
    DsiBusyTiming498 aggregate;
    for (unsigned mode = 0; mode < 3; ++mode) {
        DiagnosticPort port;
        port.omitBusy = mode == 1;
        port.failRead = mode == 2;
        M::Ownership buffers;
        uint32_t report[C::Words]{};
        assert(M::present(port, buffers, 1, 1, Back, 1, 1, 100000, report));
        assert(report[C::Status] == C::TransferObserved && !report[C::Retain]);
        assert(report[C::DsiUs] == 8001 && report[C::BusyUs] == (mode == 0 ? 2001 : 0));
        assert(report[C::BusyReadFailed] == unsigned(mode == 2));
        assert(buffers.shown().to == Back && buffers.writableAddress() == Front && port.commands == 1);
        assert(port.readsDuringTransfer == (mode == 0 ? 3 : mode == 1 ? 8 : 1));
        aggregate.note(report[C::BusyUs], report[C::BusyReadFailed], report[C::DsiUs]);
    }
    assert(aggregate.count == 3 && aggregate.observed == 1 && aggregate.readFailures == 1);
    assert(aggregate.toBusyUs == 2000 && aggregate.busyToDoneUs == 6000);
    aggregate.note(9000, 0, 8001);
    assert(aggregate.count == 4 && aggregate.observed == 1);
    std::puts("PASS v498 first busy, missed and failed diagnostic reads with unchanged transfer retirement");
}
