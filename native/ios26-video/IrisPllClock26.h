/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7NativeClockRoot.h"
class ZornGen7DarwinBoardOwner;
// Real native clock hardware/init and callback fields. The existing CCF root
// supplies its own live rate/count/parent projections when it registers this
// hardware. Construction neither registers nor reads/enables a PLL.
class IrisPllClock26 final {
    friend class ZornGen7DarwinBoardOwner;
    IrisPllClock26(unsigned,ZornGen7RegisterConfig::Region,IORecursiveLock &,
        ZornGen7Rpmh::NativeVddClassVote &,const ZornGen7Clock::NativeClockFirmwareConsumer &,
        const volatile bool &,const volatile bool &);
    IrisPllClock26(const IrisPllClock26 &)=delete;
    IrisPllClock26 &operator=(const IrisPllClock26 &)=delete;
    uint8_t flags_=0;
    uint32_t vote_register_=0,vote_mask_=0;
    bool inverted_=false;
    const ZornGen7Clock::NativePll1Configuration *config_=nullptr;
    uint64_t minimum_=0;
    const ZornGen7Clock::NativePllVcoRange *vco_;
    size_t vco_count_=1;
    const uint64_t *rate_max_;
    int32_t rate_count_=11,level_=0,class_count_=0;
    ZornGen7Rpmh::NativeVddClassVote *primary_;
    ZornGen7Rpmh::ActualClockVddFields vdd_{};
    ZornGen7Rpmh::ActualClockVddRateFields rate_hooks_{};
    ZornGen7Clock::ActualPllAtomicBinding atomic_{};
    ZornGen7Clock::ActualPllPrepareBinding prepare_{};
    ZornGen7Clock::ActualPll1RateFields rate_{};
    ZornGen7Clock::ActualNativeClockProviderFields fields_{};
    ZornGen7Clock::NativeClockSourceParent parent_{};
    ZornGen7Clock::ActualNativeClockInitData init_{};
    ZornGen7Clock::NativeClockHardware hardware_{&init_};
};
