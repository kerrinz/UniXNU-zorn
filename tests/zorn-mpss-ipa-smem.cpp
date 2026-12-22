// SPDX-License-Identifier: BSD-2-Clause-Patent
// Link with the Houji battery/QcomSmem.c implementation.
#include "../drivers/ZornAudio/ZornMpssIpaSmem.h"
#include <cassert>
#include "../native/video/platform/Sm8650AppsSmmuPlan.h"
using namespace ZornMpss;
int main() {
    static uint32_t words[32768];
    QcomSmem mem = {reinterpret_cast<volatile uint8_t *>(words),sizeof words};
    QcomSmemPartition part = {0x1000,0x18000,64,1,0};
    auto *header = words + part.offset/4;
    header[3] = 32;
    header[4] = part.size;
    constexpr unsigned fifo = 16384;
    IpaTable info = {};
    assert(!qcom_smem_alloc(&mem,&part,479,fifo));
    const auto low = header[3];
    part.host0 = 2;
    assert(reserveIpaTable(mem,part,fifo,info) == QcomSmemBadPartition);
    part.host0 = 1;
    header[4] = part.size = low + ipaTableBytes + 16 + fifo;
    assert(reserveIpaTable(mem,part,fifo,info) == QcomSmemNoSpace && header[3] == low);
    header[4] = part.size = low + ipaTableBytes + 40 + fifo + ((QCOM_SMP2P_ITEM_BYTES+7u)&~7u);
    assert(reserveIpaTable(mem,part,fifo,info) == QcomSmemNoSpace && header[3] == low);
    part.size = 0x18000;
    header[4] = part.size;
    assert(!reserveIpaTable(mem,part,fifo,info) && info.created);
    assert(info.remaining == part.size-header[3]);
    uint32_t at = 0, bytes = 0;
    assert(!qcom_smem_find(&mem,&part,497,&at,&bytes) && bytes == 45056);
    assert(info.offset == at);
    const auto pages = ipaSmemPages(part,info);
    assert(pages.base == 0x81d05000 && pages.bytes == 12*4096 && pages.offset == 64);
    assert(ipaSmemPages(part,{0,0x2000,false}).bytes == 11*4096);
    assert(!ipaSmemPages(part,{0,0x10008,false}).bytes);
    assert(!ipaSmemPages(part,{0,0xfffffff8,false}).bytes);
    qcom_smem_write32(&mem,at,123);
    assert(!reserveIpaTable(mem,part,fifo,info) && !info.created);
    assert(info.offset == at);
    assert(qcom_smem_read32(&mem,at) == 123);
    assert(!qcom_smem_alloc(&mem,&part,435,QCOM_SMP2P_ITEM_BYTES));
    assert(!qcom_smem_alloc(&mem,&part,480,fifo));
    assert(!qcom_smem_find(&mem,&part,480,&at,&bytes) && bytes == fifo);
    header[3] = 32;
    assert(!qcom_smem_alloc(&mem,&part,497,ipaTableBytes));
    assert(!reserveIpaTable(mem,part,fifo,info) && !info.created);
    assert(ipaSmemPages(part,info).offset == 48);
    header[3] = 32;
    assert(!qcom_smem_alloc(&mem,&part,497,256));
    assert(reserveIpaTable(mem,part,fifo,info) == QcomSmemCorrupt && !info.created);

    static uint32_t regs[0x10000/4];
    regs[0x20/4] = (1u<<30) | 4;
    regs[0x24/4] = 4;
    regs[0x28/4] = 1u<<12;
    const sm8650_apps_smmu_io io = {nullptr, [](void *, uint32_t off) { return regs[off/4]; },nullptr};
    const uint16_t streams[] = {0x4a0,0x4a2};
    sm8650_apps_smmu_domain ap = {}, uc = {};
    assert(!sm8650_apps_smmu_plan(&io,streams,2,&ap,&uc));
    assert(ap.bank == 3 && uc.bank == 2 && ap.asid != uc.asid && ap.slot[0] != uc.slot[0]);
    assert(ap.count == 1 && uc.count == 1 && ap.sid[0] == 0x4a0 && uc.sid[0] == 0x4a2);
    bool excluded[128] = {};
    excluded[3] = true;
    assert(!sm8650_apps_smmu_plan_available(&io,streams,2,&ap,&uc,excluded));
    assert(ap.bank == 2 && uc.bank == 1);
    excluded[2] = true;
    assert(sm8650_apps_smmu_plan_available(&io,streams,2,&ap,&uc,excluded) == -ENOSPC);
    regs[0x5000/4] = regs[0x4000/4] = 1;
    assert(sm8650_apps_smmu_plan(&io,streams,2,&ap,&uc) == -ENOSPC);
    assert(!sm8650_apps_smmu_plan(&io,streams,2,&ap,nullptr) && ap.count == 2 && ap.bank == 1);
    regs[0x800/4] = 0x800104a2;
    assert(sm8650_apps_smmu_plan(&io,streams,2,&ap,&uc) == -EBUSY);
}
