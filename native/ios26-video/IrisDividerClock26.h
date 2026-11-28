/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7NativeClockRoot.h"
#include "ZornGen7HubReadOnlyDivider.h"
class ZornGen7DarwinBoardOwner;
class IrisDividerClock26 final {
    friend class ZornGen7DarwinBoardOwner;
    IrisDividerClock26(unsigned,ZornGen7RegisterConfig::Region,IORecursiveLock &,
        ZornGen7Clock::NativeClockHardware &,const ZornGen7Clock::NativeClockFirmwareConsumer &,
        const volatile bool &,const volatile bool &);
    IrisDividerClock26(const IrisDividerClock26 &)=delete;IrisDividerClock26 &operator=(const IrisDividerClock26 &)=delete;
    ZornGen7Clock::HubReadOnlyDivider divider_;
    ZornGen7Clock::NativeClockHardware *parents_[1];
    ZornGen7Clock::ActualNativeClockProviderFields provider_{};
    ZornGen7Clock::ActualNativeClockInitData init_{};
    ZornGen7Clock::NativeClockHardware hardware_{&init_};
};
