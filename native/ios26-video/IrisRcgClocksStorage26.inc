/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisRcgClock26.h"
namespace {
struct IrisRcgClocksStorage26 {
    enum Phase {Empty,Prepared,Transition,Registered,Retained};
    Phase phase=Empty;
    // Reuse the existing native fixed-clock implementation. Its immutable
    // rate/accuracy come from the actual retained sleep_clk DT node.
    OwnedBoardXo *sleep=nullptr;
    IORegistryEntry *sleep_node=nullptr;
    const ZornGen7Clock::NativeClockFirmwareNode *sleep_provider=nullptr;
    ZornGen7Clock::NativeClockHardware *sleep_hardware[1]{};
    ZornGen7Clock::ClockCoreFactoryResult sleep_core{};
    ZornGen7Clock::ClockNamespaceAssessment sleep_namespace=ZornGen7Clock::ClockNamespaceAssessment::InputUnavailable;
    bool sleep_orphans=false;
    IrisRcgClock26 *clocks[5]{};
    ZornGen7Clock::ClockCoreFactoryResult cores[5]{};
};
}
