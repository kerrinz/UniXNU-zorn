/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_LUCID_OLE_CONFIGURE_H
#define ZORN_LUCID_OLE_CONFIGURE_H
#include <stdint.h>
namespace ZornLucidOle {
struct ConfigureResult { bool source_return_available; int32_t source_return; };
// Shared GPUCC/VIDEOCC LUCID_OLE configuration sequence, factored from the
// existing native K80 implementation of MiCode d9e81e6. The bus owns actual
// bounds and ordered IO. Configuration is source data, not power/clock rights.
// Positive1 means already RUN+OUTCTRL, exactly as the source helper returns.
template<class Bus, class Configuration>
ConfigureResult configure(Bus &bus, uint32_t base, const Configuration &config)
{
    const uint32_t mode=base, opmode=base+4u, l_val=base+0x10u;
    const uint32_t alpha=base+0x14u, user_ctl=base+0x18u, user_ctl_u=base+0x1cu;
    const uint32_t config_ctl=base+0x20u, config_ctl_u=base+0x24u, config_ctl_u1=base+0x28u;
    const uint32_t test_ctl=base+0x2cu, test_ctl_u=base+0x30u, test_ctl_u1=base+0x34u, test_ctl_u2=base+0x38u;
    if (!bus.fits(user_ctl) || !bus.fits(mode) || !bus.fits(opmode) || !bus.fits(l_val)) return {false,0};
    bus.update(user_ctl,7u,7u);
    const uint32_t actual_mode=bus.read(mode), actual_opmode=bus.read(opmode);
    if ((actual_opmode&1u) && (actual_mode&1u)) return {true,1};
    if (bus.read(l_val)&0xffffu) return {true,0};
    if (config.l) bus.update(l_val,0xffffu,config.l);
    if (config.cal_l_ringosc) {
        bus.update(l_val,0x00ff0000u,config.cal_l<<16u);
        bus.update(l_val,0xff000000u,config.cal_l_ringosc<<24u);
    } else if (config.cal_l) bus.update(l_val,0xffff0000u,config.cal_l<<16u);
    else bus.write(mode,0x44u<<16u); // OLE's absent CAL_L register designator is0.
    auto store=[&](uint32_t at,uint32_t value) {
        if (!value) return true; if (!bus.fits(at)) return false; bus.write(at,value); return true;
    };
    if (!store(alpha,config.alpha) || !store(config_ctl,config.config_ctl_val) ||
        !store(config_ctl_u,config.config_ctl_hi_val) || !store(config_ctl_u1,config.config_ctl_hi1_val)) return {false,0};
    if (config.user_ctl_val) bus.write(user_ctl,config.user_ctl_val|7u);
    if (!store(user_ctl_u,config.user_ctl_hi_val) || !store(test_ctl,config.test_ctl_val) ||
        !store(test_ctl_u,config.test_ctl_hi_val) || !store(test_ctl_u1,config.test_ctl_hi1_val) ||
        !store(test_ctl_u2,config.test_ctl_hi2_val)) return {false,0};
    bus.update(mode,1u,0u); bus.write(opmode,0u); bus.barrier(); bus.update(mode,1u<<2,1u<<2);
    return {true,0};
}
}
#endif
