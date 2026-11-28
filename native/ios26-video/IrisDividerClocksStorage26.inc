/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisDividerClock26.h"
namespace {
struct IrisDividerClocksStorage26 {
    enum Phase {Empty,Transition,Prepared,Registered,Retained};
    Phase phase=Empty;
    IrisDividerClock26 *clocks[4]{};
    ZornGen7Clock::ClockCoreFactoryResult cores[4]{};
};
}
