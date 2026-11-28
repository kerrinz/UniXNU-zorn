/* SPDX-License-Identifier: GPL-2.0-only */
namespace {
struct IrisInterfaceStorage26 {
    enum Phase {Empty,Prepared,Transition,Enabled,Released,Retained};
    ZornGen7Clock::ActualGccAtomicBinding atomic{};
    ZornGen7Clock::ActualNativeClockProviderFields provider{};
    const uint64_t *rate_max=nullptr;
    int32_t rate_count=0,level=0,class_count=0;
    ZornGen7Rpmh::NativeVddClassVote *primary=nullptr;
    ZornGen7Rpmh::ActualClockVddFields vdd{};
    ZornGen7Rpmh::ActualClockVddRateFields rate_hooks{};
    bool provider_bound=false,attempted=false;
    Phase phase=Empty;
};
}
