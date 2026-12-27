// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornDpuCommandTransfer339.h"

namespace ZornPostAutoRefresh479 {

constexpr unsigned SampleMs = 1000;
constexpr uint32_t Inherited = 0x8000003c;
enum Field : unsigned { Config, BeginUs, EndUs, InterfaceFrames, MdpFrames, TearReads, CopiedBefore, CopiedAfter, TearFrames, Words };

// Runs with the display lease still held after a verified restore. The
// ordinary presenter can continue writing the front buffer during this read.
template<class Port, class CopySnapshot>
bool sample(Port &port, uint32_t (&out)[Words], CopySnapshot copySnapshot, uint32_t expected = Inherited, unsigned durationMs = SampleMs, bool *lateWindow = nullptr)
{
    namespace Cmd = ZornDpuCommandTransfer339;
    if (lateWindow) *lateWindow = false;
    constexpr uint32_t registers[] = {Cmd::InterfaceFrames, 0xa4, 0x298};
    uint32_t first[3]{}, last[3]{};
    const auto take = [&](uint32_t (&values)[3]) {
        uint32_t config = 0;
        if (!port.lease() || !port.readIntf(Cmd::AutoRefreshConfig, config) || config != expected)
            return false;
        for (unsigned i = 0; i != 3; ++i)
            if (!port.readIntf(registers[i], values[i])) return false;
        return port.readIntf(Cmd::AutoRefreshConfig, config) && config == expected && port.lease();
    };
    if (durationMs < SampleMs || durationMs > 120000) return false;
    const uint64_t durationUs = uint64_t(durationMs) * 1000;
    const uint64_t begin = port.nowUs();
    const auto copiedBefore = copySnapshot();
    if (!take(first)) return false;
    port.delayMs(durationMs);
    if (!take(last)) return false;
    const auto copiedAfter = copySnapshot();
    const uint64_t end = port.nowUs();
    if (end < begin || end - begin < durationUs - 10000 || end >= 300000000)
        return false;
    if (end - begin > durationUs + 500000) {
        if (lateWindow) *lateWindow = true;
        return false;
    }
    out[Config] = expected;
    out[BeginUs] = uint32_t(begin);
    out[EndUs] = uint32_t(end);
    for (unsigned i = 0; i != 3; ++i) out[InterfaceFrames + i] = last[i] - first[i];
    out[CopiedBefore] = copiedBefore;
    out[CopiedAfter] = copiedAfter;
    out[TearFrames] = uint16_t((last[2] >> 16) - (first[2] >> 16));
    return true;
}

template<class Port>
bool sample(Port &port, uint32_t (&out)[Words])
{
    return sample(port, out, [] { return uint32_t(0); });
}

} // namespace ZornPostAutoRefresh479
