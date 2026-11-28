/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7NativeClockRoot.h"
class ZornGen7DarwinBoardOwner;
class IrisBranchClock26 final {
    friend class ZornGen7DarwinBoardOwner;
    IrisBranchClock26(unsigned,ZornGen7RegisterConfig::Region,IORecursiveLock &,
        ZornGen7Clock::NativeClockHardware &,const ZornGen7Clock::NativeClockFirmwareConsumer &,
        const volatile bool &,const volatile bool &);
    IrisBranchClock26(const IrisBranchClock26 &)=delete;IrisBranchClock26 &operator=(const IrisBranchClock26 &)=delete;
    const uint64_t *rate_max_=nullptr;
    int32_t rate_count_=0,level_=0,class_count_=0;
    ZornGen7Rpmh::NativeVddClassVote *primary_=nullptr;
    ZornGen7Rpmh::ActualClockVddFields vdd_{};
    ZornGen7Rpmh::ActualClockVddRateFields hooks_{};
    ZornGen7Clock::ActualGccAtomicBinding atomic_{};
    ZornGen7Clock::NativeClockHardware *parents_[1];
    ZornGen7Clock::ActualNativeClockProviderFields provider_{};
    ZornGen7Clock::ActualNativeClockInitData init_{};
    ZornGen7Clock::NativeClockHardware hardware_{&init_};
};
