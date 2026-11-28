/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7NativeClockRoot.h"
class ZornGen7DarwinBoardOwner;
class IrisRcgClock26 final {
    friend class ZornGen7DarwinBoardOwner;
    IrisRcgClock26(unsigned,ZornGen7RegisterConfig::Region,IORecursiveLock &,
        ZornGen7Rpmh::NativeVddClassVote &,ZornGen7Rpmh::NativeVddClassVote &,
        ZornGen7Clock::NativeClockHardware &,ZornGen7Clock::NativeClockHardware &,
        const ZornGen7Clock::NativeClockFirmwareConsumer &,const volatile bool &,const volatile bool &);
    IrisRcgClock26(const IrisRcgClock26 &)=delete;IrisRcgClock26 &operator=(const IrisRcgClock26 &)=delete;
    // Source-static software state only. CCF registration supplies live
    // prepare/rate/parent fields and reads actual clock state separately.
    uint64_t current_=0,configured_=0;
    const uint64_t *rate_max_=nullptr;
    int32_t rate_count_=0,level_=0,class_count_=0;
    ZornGen7Rpmh::NativeVddClassVote *classes_[2]{},*primary_=nullptr;
    ZornGen7Rpmh::ActualClockVddFields vdd_{};
    ZornGen7Rpmh::ActualClockVddRateFields rate_hooks_{};
    ZornGen7Clock::ActualRcgAtomicBinding atomic_{};
    ZornGen7Clock::ActualRcgFields rate_{};
    ZornGen7Clock::ActualNativeClockProviderFields fields_{};
    ZornGen7Clock::NativeClockSourceParent parents_[2]{};
    ZornGen7Clock::ActualNativeClockInitData init_{};
    ZornGen7Clock::NativeClockHardware hardware_{&init_};
};
