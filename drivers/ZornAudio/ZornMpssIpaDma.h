// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornMpssIpaSmem.h"
#include "ZornMpssIpa.h"
#include "ArmSmmu4KLive.h"
#include "ArmSmmu4KStreams.h"

namespace ZornMpss {
// Two disjoint 1 GiB regions, SMEM can straddle a 2 MiB boundary.
// One L1 root, two L2 and up to four L3 tables. AP only, never the UC stream.
constexpr unsigned ipaTablePages = 7;
constexpr unsigned ipaUcOffset = 4096*ipaTablePages;
constexpr unsigned ipaRingsOffset = ipaUcOffset + 4096;
constexpr unsigned ipaCommandBytes = 8192;
// Modem downlink, uplink and LAN exception buffers.
constexpr unsigned ipaPacketBytes = 8*8192+8*4096+4*8192;
constexpr unsigned ipaDmaBytes = gsiRingBytes+ipaCommandBytes+ipaPacketBytes;
constexpr unsigned ipaPoolBytes = ipaRingsOffset+ipaDmaBytes;
constexpr unsigned ipaMaxLeaves = 14+ipaDmaBytes/4096;
constexpr unsigned ipaWidths[] = {32,36,40,42,44,48};
inline ArmSmmu4KStatus buildIpaAp(IpaIdentity smem, uint32_t id2, uint64_t physical,
                                  uint64_t *pool, ArmSmmu4KResult &result, bool rings = false) {
    result = {};
    const unsigned code = (id2 >> 4) & 15;
    if (!(id2 & (1u<<12)) || code >= 6 || !physical || smem.offset >= 4096 ||
        (smem.offset & 7) || smem.bytes != ipaTableBytes + (smem.offset ? 4096 : 0) ||
        (smem.base & 4095) || smem.base < 0x81d00000 ||
        smem.base > 0x81f00000-smem.bytes) return ArmSmmu4KBadRange;
    if (rings && physical > (1ULL << ipaWidths[code])-ipaPoolBytes) return ArmSmmu4KBadRange;
    const ArmSmmu4KConfig cfg = {32,ipaWidths[code],physical,ipaMaxLeaves};
    constexpr unsigned rw = ArmSmmu4KRead | ArmSmmu4KWrite;
    const ArmSmmu4KRange ranges[] = {
        {ipaImem.base,ipaImem.base,ipaImem.bytes,rw,0,2},
        {gsiRingBase,physical+ipaRingsOffset,ipaDmaBytes,rw,1,3},
        {smem.base,smem.base,smem.bytes,rw,0,2}
    };
    if (rings) return ArmSmmu4KBuild(&cfg,ranges,3,pool,ipaTablePages,&result);
    const ArmSmmu4KRange identity[] = {ranges[0],ranges[2]};
    return ArmSmmu4KBuild(&cfg,identity,2,pool,ipaTablePages,&result);
}

// An empty UC address space. No AP filter tables, rings or data buffers
// are implicitly shared. Only the owned root exists before GSI setup.
struct IpaUcRoot {
    uint64_t physical;
    uint64_t *words;
    ArmSmmu4KTablePages pages;
    ArmSmmu4KLiveArena arena;
    ArmSmmu4KLiveState state;
    static int full(void *,uint64_t *,volatile uint64_t **) { return -1; }
    static volatile uint64_t *find(void *arg,uint64_t pa) {
        auto &root = *static_cast<IpaUcRoot *>(arg);
        return pa == root.physical ? root.words : nullptr;
    }
    static int overlaps(void *arg,uint64_t pa,uint64_t bytes) {
        const auto base = static_cast<IpaUcRoot *>(arg)->physical;
        return bytes && (pa <= base ? bytes > base-pa : pa-base < 4096);
    }
    ArmSmmu4KStatus prepare(uint64_t pa,uint64_t *va,unsigned bits) {
        if (!pa || (pa & 4095) || !va || words) return ArmSmmu4KArgument;
        physical = pa;
        words = va;
        pages = {this,full,find,overlaps};
        arena.config = {32,bits,pa,0x20000};
        arena.iova = 0x20000000;
        arena.bytes = 0x20000000;
        arena.pages = &pages;
        auto rc = ArmSmmu4KLivePrepare(&arena,&state);
        if (rc) return rc;
        ArmSmmu4KLiveResult result = {};
        return ArmSmmu4KLiveAudit(&arena,&state,nullptr,0,&result);
    }
};
}

namespace ZornMpss {
// The caller keeps a single contiguous allocation. Table and UC root
// pages precede the AP ring slice and are absent from both DMA views.
struct IpaDomains {
    ArmSmmu4KConfig apConfig;
    ArmSmmu4KResult apTables;
    IpaUcRoot uc;
    ArmSmmu4KContextConfig apContext, ucContext;
    ArmSmmu4KStatus prepare(IpaIdentity smem,uint32_t id0,uint32_t id2,
                            unsigned apAsid,unsigned ucAsid,uint64_t pa,
                            uint64_t *pool,size_t bytes) {
        if (!pool || bytes < ipaPoolBytes || !apAsid || !ucAsid || apAsid == ucAsid ||
            uc.words || pa < (1ULL<<32)) return ArmSmmu4KArgument;
        auto rc = buildIpaAp(smem,id2,pa,pool,apTables,true);
        if (rc) return rc;
        apConfig = {32,ipaWidths[(id2>>4)&15],pa,ipaMaxLeaves};
        rc = uc.prepare(pa+ipaUcOffset,pool+ipaUcOffset/8,apConfig.output_bits);
        if (rc) return rc;
        apContext = {&apConfig,nullptr,&apTables,nullptr,id0,id2,apAsid,1,0,1,0};
        ucContext = {&uc.arena.config,nullptr,&uc.state.tables,nullptr,id0,id2,ucAsid,1,0,1,0};
        ArmSmmu4KContextImage image = {};
        rc = ArmSmmu4KEncodeContext(&apContext,&image);
        return rc ? rc : ArmSmmu4KEncodeContext(&ucContext,&image);
    }
};
}
