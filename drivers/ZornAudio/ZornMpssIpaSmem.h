// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "QcomSmem.h"
#include "QcomSmp2p.h"

namespace ZornMpss {
// Linux ipa_mem.c SMEM_IPA_FILTER_TABLE, pineapple data/ipa.dtsi
// qcom,ipa-q6-smem-size. This is not the RMTFS or GSI firmware region.
constexpr uint16_t ipaTableId = 497;
constexpr uint32_t ipaTableBytes = 45056;
struct IpaTable {
    uint32_t remaining, offset;
    bool created;
};

// K80 ipa_smmu_ap only. Addresses are identity IOVAs outside the
// dynamic 0x20000000..0x3fffffff pool. Never expose a neighbouring partition.
// Retain the byte offset separately. Only the exact payload can be
// advertised, even though an inactive LPAE table describes whole pages.
struct IpaIdentity { uint32_t base, bytes, offset = 0; };
// pineapple-ipa.dtsi overrides ipa.dtsi's additional-mapping.
constexpr IpaIdentity ipaImem = {0x14683000,0x2000};
inline IpaIdentity ipaSmemPages(const QcomSmemPartition &part, const IpaTable &table) {
    constexpr uint32_t mask = 4095, base = 0x81d00000, size = 0x200000;
    if (part.offset >= size || part.size > size-part.offset || !table.offset ||
        table.offset > size-ipaTableBytes || (table.offset & 7)) return {};
    const uint32_t first = table.offset & ~mask;
    const uint32_t end = (table.offset + ipaTableBytes + mask) & ~mask;
    if (part.size < 48 || table.offset < part.offset+48 || first < part.offset || end > part.offset + part.size) return {};
    return {base+first,end-first,table.offset-first};
}

// Called under the SMEM mutex, after allocating the AP-owned transport
// objects and before releasing either modem PAS image from reset.
inline int reserveIpaTable(const QcomSmem &mem, const QcomSmemPartition &part,
                           uint32_t fifoBytes, IpaTable &table) {
    table = {};
    if (!((part.host0 == 0 && part.host1 == 1) || (part.host0 == 1 && part.host1 == 0)) ||
        (part.offset & 7) || part.size < 32 || part.size > mem.size ||
        part.offset > mem.size - part.size) return QcomSmemBadPartition;
    const auto low = qcom_smem_read32(&mem,part.offset+12);
    const auto high = qcom_smem_read32(&mem,part.offset+16);
    if (low < 32 || low > high || high > part.size || (low & 7)) return QcomSmemCorrupt;
    table.remaining = high-low;
    uint32_t at = 0, bytes = 0;
    int rc = qcom_smem_find(&mem,&part,ipaTableId,&at,&bytes);
    if (rc && rc != QcomSmemMissing) return rc;
    // Each uncached object has a 16-byte header and 8-byte alignment.
    // Preserve room for the remote SMP2P item and GLINK RX FIFO.
    constexpr uint32_t entry = 16;
    const uint64_t needed = 2*entry + ((QCOM_SMP2P_ITEM_BYTES+7u)&~7u) +
                            ((uint64_t(fifoBytes)+7)&~7ULL);
    // Keep the stock uncached layout. r434 with nonzero padding_hdr
    // timed out before remote SMP2P appeared. Round only the inactive
    // IOMMU mapping as in Xiaomi drivers/net/ipa/ipa_mem.c.
    if (table.remaining < needed + (rc ? entry + ipaTableBytes : 0)) return QcomSmemNoSpace;
    if (rc == QcomSmemMissing) {
        rc = qcom_smem_alloc(&mem,&part,ipaTableId,ipaTableBytes);
        if (rc) return rc;
        table.created = true;
        table.remaining -= entry + ipaTableBytes;
        rc = qcom_smem_find(&mem,&part,ipaTableId,&at,&bytes);
        if (rc) return rc;
    }
    if (bytes != ipaTableBytes || bytes > part.size || (at & 7) || at < part.offset+32 ||
        at > part.offset+part.size-bytes) return QcomSmemCorrupt;
    table.offset = at;
    return 0;
}
}
