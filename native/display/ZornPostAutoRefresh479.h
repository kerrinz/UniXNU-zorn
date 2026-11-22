// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornDpuCommandTransfer339.h"

namespace ZornPostAutoRefresh479 {

constexpr unsigned SampleMs = 1000;
constexpr uint32_t Inherited = 0x8000003c;
enum Field : unsigned { Config, BeginUs, EndUs, InterfaceFrames, MdpFrames, TearReads, Words };

// Runs with the display lease still held after a verified restore. The
// ordinary presenter can continue writing the front buffer during this read.
template<class Port>
bool sample(Port &port, uint32_t (&out)[Words])
{
    namespace Cmd = ZornDpuCommandTransfer339;
    constexpr uint32_t registers[] = {Cmd::InterfaceFrames, 0xa4, 0x298};
    uint32_t first[3]{}, last[3]{};
    const auto take = [&](uint32_t (&values)[3]) {
        uint32_t config = 0;
        if (!port.lease() || !port.readIntf(Cmd::AutoRefreshConfig, config) || config != Inherited)
            return false;
        for (unsigned i = 0; i != 3; ++i)
            if (!port.readIntf(registers[i], values[i])) return false;
        return port.readIntf(Cmd::AutoRefreshConfig, config) && config == Inherited && port.lease();
    };
    const uint64_t begin = port.nowUs();
    if (!take(first)) return false;
    port.delayMs(SampleMs);
    if (!take(last)) return false;
    const uint64_t end = port.nowUs();
    if (end < begin || end - begin < 990000 || end - begin > 1500000 || end >= 300000000)
        return false;
    out[Config] = Inherited;
    out[BeginUs] = uint32_t(begin);
    out[EndUs] = uint32_t(end);
    for (unsigned i = 0; i != 3; ++i) out[InterfaceFrames + i] = last[i] - first[i];
    return true;
}

} // namespace ZornPostAutoRefresh479
