/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_VIDEO_PLL_CONFIGURATION_H
#define ZORN_VIDEO_PLL_CONFIGURATION_H
#include <stdint.h>
namespace ZornVideoPll {
// Exact K80 pineapple-videocc-v2 configurations from MiCode d9e81e6.
// The helper is templated to reuse the existing native configuration type.
// These are register initialization values; they do not establish live rates.
template<class Configuration> Configuration configuration(unsigned index)
{
    Configuration c{};
    c.l=index==0?0x1e:0x2b; c.cal_l=0x44; c.cal_l_ringosc=0x44;
    c.alpha=index==0?0xa000:0xc000;
    c.config_ctl_val=0x20485699; c.config_ctl_hi_val=0x00182261; c.config_ctl_hi1_val=0x82aa299c;
    c.user_ctl_hi_val=5; c.test_ctl_hi_val=3; c.test_ctl_hi1_val=0x9000; c.test_ctl_hi2_val=0x34;
    return c;
}
// pineapple-videocc-v2 probe fixup; child RCG tables must use the same variant.
// These source clocks stay enabled across ordinary runtime suspend. They are
// not the runtime-managed GCC interface and are not fault-recovery resets.
template<class Bus> bool keepControllerClocks(Bus &bus)
{
    if(!bus.fits(0x80f4u) || !bus.fits(0x8124u) || !bus.fits(0x8150u))return false;
    bus.update(0x80f4u,1u,1u);
    bus.update(0x8124u,1u,1u);
    bus.update(0x8150u,1u,1u);
    return true;
}
}
#endif
