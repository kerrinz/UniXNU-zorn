// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host-only SMMUv2 peer. Link with ArmSmmu4K{,Context,Program,Streams,Live}.c
#include "../drivers/ZornAudio/ZornMpssIpaRoutes.h"
#include <cassert>
#include <cstring>
using namespace ZornMpss;
static uint32_t regs[0x100000/4];
static unsigned writes,failOffset;
static int writeReg(void *,size_t at,uint32_t v) {
    ++writes;
    if (at == failOffset) return -1;
    regs[at/4] = (at > 0x80000 && (at & 4095) == 0x58) ? 0 : v;
    return 0;
}
int main() {
    const ArmSmmu4KIo io = {nullptr,sizeof regs,
        [](void *,size_t at,uint32_t *v) { *v = regs[at/4]; return 0; },
        [](void *,size_t at,uint64_t *v) { memcpy(v,regs+at/4,8); return 0; },
        writeReg, [](void *,size_t at,uint64_t v) { memcpy(regs+at/4,&v,8); return 0; },
        [](void *) { return 0; }};
    static uint64_t pool[ipaPoolBytes/8];
    IpaDomains pair = {};
    assert(!pair.prepare({0x81d05000,49152,472},0x4c017e6b,0x5111,131,129,
                         0x900000000ULL,pool,sizeof pool));
    sm8650_apps_smmu_domain ap = {}, uc = {};
    ap.count = uc.count = 1;
    ap.sid[0] = 0x4a0; uc.sid[0] = 0x4a2;
    ap.slot[0] = 9; uc.slot[0] = 10;
    ap.asid = 131; uc.asid = 129;
    ap.bank = 67; uc.bank = 65;
    for (int mode = 0; mode < 4; ++mode) {
        memset(regs,0,sizeof regs);
        regs[0] = 0x2d0406;
        regs[8] = 0x4c017e6b; regs[9] = 0x60000047; regs[10] = 0x5111;
        regs[0xc24/4] = regs[0xc28/4] = 0x20000;
        writes = 0;
        if (mode == 1) regs[0x800/4] = 0x800004a2;
        failOffset = mode == 2 ? 0x828 : ~0u;
        IpaRoutes routes = {};
        const auto rc = routes.attach(io,pair,ap,uc);
        if (mode == 1) { assert(rc && !writes && routes.phase == IpaRoutes::Fresh); continue; }
        if (mode == 2) { assert(rc && routes.phase == IpaRoutes::Retain && regs[0xc24/4] == 0x20000); continue; }
        assert(!rc && routes.phase == IpaRoutes::Attached);
        assert(regs[0xc24/4] == 67 && regs[0xc28/4] == 65);
        if (mode == 3) regs[0xc28/4] = 66;
        const auto stop = routes.stop(io);
        if (mode == 3) { assert(stop && regs[0xc28/4] == 66 && routes.phase == IpaRoutes::Retain); continue; }
        assert(!stop && routes.phase == IpaRoutes::Disabled);
        assert(!(regs[0xc3000/4]&1) && !(regs[0xc1000/4]&1));
        assert(regs[0xc24/4] == 0x20000 && regs[0xc28/4] == 0x20000);
    }
}
