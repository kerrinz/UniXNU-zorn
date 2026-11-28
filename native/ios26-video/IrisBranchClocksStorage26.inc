/* SPDX-License-Identifier: GPL-2.0-only */
#include "IrisBranchClock26.h"
#include "qcom,videocc-pineapple.h"
namespace {
struct IrisBranchClocksStorage26 {
    enum Phase {Empty,Transition,Prepared,Published,Retained};
    Phase phase=Empty;
    // The Qcom firmware namespace borrows this table for the board lifetime.
    ZornGen7Clock::NativeClockHardware *regmap[VIDEO_CC_XO_CLK_SRC + 1]{};
    IrisBranchClock26 *clocks[8]{};
    ZornGen7Clock::ClockCoreFactoryResult cores[8]{};
};
}
