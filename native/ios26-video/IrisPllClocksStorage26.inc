/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisPllClock26.h"
namespace {
struct IrisPllClocksStorage26 {
    OwnedNativeClockController *controller=nullptr;
    ZornGen7Clock::NativeClockFirmwareNode node{};
    ZornGen7Clock::NativeClockFirmwareConsumer consumer{};
    ZornGen7Clock::NativeClockFirmwareSpecifier clocks[4]{};
    const char *names[4]{"bi_tcxo","bi_tcxo_ao","sleep_clk","iface"};
    size_t extents[4]{sizeof("bi_tcxo"),sizeof("bi_tcxo_ao"),sizeof("sleep_clk"),sizeof("iface")};
    uint32_t iface=187;
    IrisPllClock26 *pll[2]{};
    bool attempted=false,ready=false,retained=false;
};
}
