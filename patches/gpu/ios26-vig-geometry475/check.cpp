// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornVigMediaGeometry.h"
#include <cassert>

namespace V = ZornVigMediaGeometry;
namespace C = ZornDpuCommandTransfer339;

struct K80 {
    unsigned clockChecks = 0, loseClock = 0, routeReads = 0, scalerReads = 0;
    bool blockRead = false, changeGeometry = false, pendingFlush = false, wrongAddress = false;

    bool clock() { return ++clockChecks != loseClock; }

    bool read(uint32_t offset, uint32_t &value)
    {
        ++routeReads;
        switch (offset) {
        case C::CtlTop: value = 1u << 17; return true;
        case C::CtlIntfActive: value = 2; return true;
        case C::CtlFetchActive: value = 0x30000; return true;
        case C::CtlFlush: value = pendingFlush; return true;
        }
        for (unsigned pipe = 0; pipe < 2; ++pipe) {
            const uint32_t base = ZornDpuHandoff321::PipeOffsets[pipe];
            for (unsigned field = 0; field < V::PipeWords; ++field) {
                if (offset != base + V::Register[field]) continue;
                if (field == V::ScalerMode) {
                    if (blockRead) return false;
                    value = changeGeometry && ++scalerReads > 2;
                } else if (field == V::Stride) {
                    value = ZORN_SCANOUT_STRIDE;
                } else if (field == V::Address) {
                    value = wrongAddress ? uint32_t(ZORN_SCANOUT_BACK) : uint32_t(ZORN_SCANOUT_FRONT);
                } else {
                    value = field + 32 * pipe;
                }
                return true;
            }
        }
        assert(false);
        return false;
    }

    V::State snapshot(uint32_t (&out)[V::Words])
    {
        return V::sample([&] {return clock();}, [&](uint32_t offset, uint32_t &value) {
            return read(offset, value);
        }, out);
    }
};

int main()
{
    uint32_t out[V::Words]{};
    K80 valid;
    assert(valid.snapshot(out) == V::Observed);
    assert(valid.clockChecks == 4 && valid.routeReads == 16 + 4 * V::PipeWords);
    assert(out[1 + V::DestinationSize] == V::DestinationSize);
    assert(out[1 + V::PipeWords + V::DestinationSize] == 32 + V::DestinationSize);

    uint32_t rejected[V::Words]{};
    K80 clockLost, unreadable, changed, flush, wrong;
    clockLost.loseClock = 4;
    unreadable.blockRead = true;
    changed.changeGeometry = true;
    flush.pendingFlush = true;
    wrong.wrongAddress = true;
    assert(clockLost.snapshot(rejected) == V::ClockUnavailable);
    assert(unreadable.snapshot(rejected) == V::ReadUnavailable);
    assert(changed.snapshot(rejected) == V::Changed);
    assert(flush.snapshot(rejected) == V::RouteChanged && flush.routeReads == 4);
    assert(wrong.snapshot(rejected) == V::RouteChanged);
    for (auto word : rejected) assert(word == 0);
}
