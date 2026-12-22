// SPDX-License-Identifier: BSD-2-Clause-Patent
// Link with UniXNU kits/ArmSmmu4K{,Context,Program,Audit}.c
#include "../drivers/ZornAudio/ZornMpssIpaDma.h"
#include "ArmSmmu4KAudit.h"
#include <cassert>
#include <initializer_list>
using namespace ZornMpss;
constexpr uint64_t base = 0x900000000ULL;
static uint64_t tables[ipaPoolBytes/8];
static int readDescriptor(void *,uint64_t pa,uint64_t *out) {
    if ((pa & 7) || pa < base || pa-base >= sizeof tables) return -1;
    *out = tables[(pa-base)/8];
    return 0;
}
int main() {
    IpaDomains pair = {};
    constexpr IpaIdentity item = {0x81d05000,49152,472};
    assert(pair.prepare(item,0x4c017e6b,0x5111,131,131,base,tables,sizeof tables));
    assert(pair.prepare(item,0x4c017e6b,0x5111,131,129,base,tables,sizeof tables-1));
    assert(!pair.prepare(item,0x4c017e6b,0x5111,131,129,base,tables,sizeof tables));
    assert(pair.apTables.leaf_pages == 58 && !pair.uc.state.tables.leaf_pages);
    const ArmSmmu4KRange all[] = {
        {0x14683000,0x14683000,8192,3,0,2},
        {0x20000000,base+0x8000,180224,3,1,3},
        {item.base,item.base,item.bytes,3,0,2}
    };
    unsigned char scratch[ipaTablePages];
    const ArmSmmu4KTableIo physicalIo = {nullptr,readDescriptor};
    const ArmSmmu4KAuditRegion expected = {all,3,ipaTablePages,4096,scratch,sizeof scratch};
    ArmSmmu4KTableAuditResult verified = {};
    assert(!ArmSmmu4KAuditTables(&physicalIo,&pair.apConfig,&pair.apTables,&expected,base,&verified));
    assert(verified.complete && verified.leaf_pages == 58);
    static uint64_t empty[512];
    IpaUcRoot uc = {};
    assert(!uc.prepare(base+0x8000,empty,36));
    assert(uc.state.tables.leaf_pages == 0 && uc.state.tables.table_pages == 1);
    assert(uc.prepare(base+0x8000,empty,36));
    IpaUcRoot dirty = {};
    empty[3] = 3;
    assert(dirty.prepare(base+0x9000,empty,36));
    constexpr unsigned id2 = 0x1020;
    ArmSmmu4KResult result = {};
    for (uint32_t addr : {0x81d06000u,0x81dff000u}) {
        assert(!buildIpaAp({addr,45056},id2,base,tables,result));
        assert(result.leaf_pages == 13 && result.table_pages == (addr == 0x81d06000 ? 5 : 6));
        const ArmSmmu4KTableIo io = {nullptr,readDescriptor};
        const ArmSmmu4KConfig cfg = {32,40,base,13};
        const ArmSmmu4KRange ranges[] = {
            {0x14683000,0x14683000,8192,3,0,2}, {addr,addr,45056,3,0,2}
        };
        unsigned char visited[ipaTablePages];
        const ArmSmmu4KAuditRegion region = {ranges,2,ipaTablePages,4096,visited,sizeof visited};
        ArmSmmu4KTableAuditResult audit = {};
        assert(!ArmSmmu4KAuditTables(&io,&cfg,&result,&region,base,&audit) && audit.complete);
        tables[1] = tables[0];
        assert(ArmSmmu4KAuditTables(&io,&cfg,&result,&region,base,&audit));
    }
    assert(!buildIpaAp({0x81d05000,49152,472},id2,base,tables,result));
    assert(result.leaf_pages == 14);
    assert(buildIpaAp({0x81d05000,45056,472},id2,base,tables,result));
    assert(buildIpaAp({0x81d05000,49152,4096},id2,base,tables,result));
    assert(buildIpaAp({0x81dff008,45056},id2,base,tables,result));
    assert(buildIpaAp({0x81eff000,45056},id2,base,tables,result));
    assert(buildIpaAp({0x81dff000,45056},id2,0x81dff000,tables,result));
    assert(buildIpaAp({0x81dff000,45056},0x1000,base,tables,result));
}
