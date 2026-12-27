// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornQseedScanout.h"

namespace ZornQseedTrace477 {

enum Stage : uint32_t { None, Lease, ScaleWrite, RegisterRead, BeforeCtl, AfterCtl, ControllerWrite };
enum Field : unsigned { Direction, Failure, Offset, Expected, Observed, Controller, Stores, Words };
inline constexpr unsigned PairedRegisters = 2 * ZornQseedScanout::PipeRegisters;

template<class Port>
class Trace {
public:
    Trace(Port &port, uint32_t (&out)[Words]) : port_(port), out_(out) {}

    void begin(uint32_t target)
    {
        for (auto &word : out_) word = 0;
        out_[Direction] = target == ZORN_SCANOUT_BACK ? 1 : 2;
    }

    bool lease()
    {
        if (port_.lease()) return true;
        fail(Lease, 0, 0, 0);
        return false;
    }

    bool writeScale(uint32_t offset, uint32_t value)
    {
        auto &written = out_[Stores];
        if (written == PairedRegisters || !port_.writeScale(offset, value)) {
            fail(ScaleWrite, offset, value, 0);
            return false;
        }
        written_[written++] = {offset, value};
        return true;
    }

    bool readMdp(uint32_t offset, uint32_t &value)
    {
        if (!port_.readMdp(offset, value)) {
            fail(RegisterRead, offset, 0, 0);
            return false;
        }
        if (out_[Stores] != PairedRegisters) return true;
        for (const auto &entry : written_) {
            if (entry.offset != offset) continue;
            if (entry.value != value)
                fail(out_[Controller] ? AfterCtl : BeforeCtl, offset, entry.value, value);
            break;
        }
        return true; // The existing round-trip code owns the acceptance decision.
    }

    void controller(uint32_t offset, uint32_t value, bool ok)
    {
        using namespace ZornDpuCommandTransfer339;
        const uint32_t step = offset == Vig0Source ? 1 : offset == Vig1Source ? 2 :
            offset == CtlFlush ? 3 : offset == CtlStart ? 4 : 0;
        if (!step) return;
        if (ok) out_[Controller] = step;
        else fail(ControllerWrite, offset, value, 0);
    }

private:
    void fail(Stage stage, uint32_t offset, uint32_t expected, uint32_t observed)
    {
        if (out_[Failure]) return;
        out_[Failure] = stage;
        out_[Offset] = offset;
        out_[Expected] = expected;
        out_[Observed] = observed;
    }

    Port &port_;
    uint32_t (&out_)[Words];
    ZornQseedScanout::RegisterValue written_[PairedRegisters]{};
};

} // namespace ZornQseedTrace477
