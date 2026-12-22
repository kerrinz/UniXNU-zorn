// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>

// pineapple.dtsi mpss_dsm_mem_reg order, exclusive to the K80 modem.
namespace ZornMpss {
struct Region { uint64_t start, length; };
constexpr Region dsm[] = {
    {0x86b00000ULL, 0x4900000ULL},
    {0x8b400000ULL, 0x800000ULL},
    {0x84800000ULL, 0x200000ULL},
};
constexpr unsigned count = sizeof(dsm) / sizeof(dsm[0]);

// Xiaomi qcom_scm_assign_mem, SMC64. Each input starts at a 64-byte
// boundary. Only the actual structure sizes are reported to SCM.
struct Destination {
    uint32_t vmid, permissions;
    uint64_t context;
    uint32_t contextBytes, reserved;
};
struct Descriptor {
    alignas(64) uint32_t source;
    uint32_t secondSource;
    alignas(64) Region memory;
    alignas(64) Destination target;
    Destination secondTarget;
    alignas(64) uint64_t extra[7];
};
static_assert(sizeof(Destination) == 24 && sizeof(Region) == 16, "SCM records");
static_assert(offsetof(Descriptor, memory) == 64 && offsetof(Descriptor, target) == 128 &&
              offsetof(Descriptor, extra) == 192 && sizeof(Descriptor) == 256, "SCM layout");

inline bool encode(Descriptor &d, uint64_t pa, unsigned index, bool reclaim = false) {
    if (index >= count || !pa || (pa & 63) || pa > UINT64_MAX - sizeof(d)) return false;
    d = {};
    constexpr uint32_t hlos = 3, mssMsa = 15;
    d.source = reclaim ? mssMsa : hlos;
    d.memory = dsm[index];
    d.target.vmid = reclaim ? hlos : mssMsa;
    d.target.permissions = 6; // read + write
    d.extra[0] = sizeof(d.source);
    d.extra[1] = pa + offsetof(Descriptor, target);
    d.extra[2] = sizeof(d.target);
    return true;
}

// K80 sharedmem-uio client 1. The separate FD reserves this exact window
// before DXE; HLOS remains an owner during the entire RMTFS session.
constexpr Region sharedRmtfs = {0xd35f0000ULL, 0x400000ULL};
// Keep one 16 KiB XNU page each for the modem DTB and IPA headers.
// The main modem retains the original upper 32 KiB. No slot aliasing
// while the secure monitor owns submitted metadata.
constexpr Region dtbSlot = {0xd39f0000ULL, 0x4000};
constexpr Region ipaSlot = {0xd39f4000ULL, 0x4000};
constexpr Region modemSlot = {0xd39f8000ULL, 0x8000};
static_assert(sharedRmtfs.start + sharedRmtfs.length == dtbSlot.start &&
              dtbSlot.start + dtbSlot.length == ipaSlot.start &&
              ipaSlot.start + ipaSlot.length == modemSlot.start &&
              modemSlot.start + modemSlot.length == 0xd3a00000ULL, "FD DMA layout");
inline Region metadataSlot(uint32_t pas, uint64_t bytes) {
    const Region r = pas == 38 ? dtbSlot : pas == 15 ? ipaSlot :
                     pas == 4 ? modemSlot : Region{};
    return bytes && bytes <= r.length ? r : Region{};
}
static_assert(offsetof(Descriptor, secondSource) == 4 &&
              offsetof(Descriptor, secondTarget) == 152, "packed SCM lists");
inline bool encodeRmtfs(Descriptor &d, uint64_t pa, bool reclaim) {
    if (!pa || (pa & 63) || pa > UINT64_MAX-sizeof(d)) return false;
    d = {};
    d.memory = sharedRmtfs;
    d.source = 3;
    d.target = {3,6,0,0,0};
    if (reclaim) d.secondSource = 15;
    else d.secondTarget = {15,6,0,0,0};
    d.extra[0] = sizeof(d.source) * (reclaim ? 2 : 1);
    d.extra[1] = pa + offsetof(Descriptor, target);
    d.extra[2] = sizeof(d.target) * (reclaim ? 1 : 2);
    return true;
}
}
