#pragma once
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSSharedPtr.h>

extern "C" volatile uint32_t zorn_gpu_llcc_diag[8] = {0, 0, 0, 0, 0, 0, 0, 0};

namespace {

enum class ZornGpuLlccSlice26 : unsigned { Graphics = 9, TableWalk = 11 };

struct ZornGpuLlccState26 {
    uint32_t stage = 0;
    uint32_t version = 0;
    uint32_t banks = 0;
    uint32_t bank = 0;
    uint32_t offset = 0;
    uint32_t observed = 0;
    uint32_t config = 0;
    uint32_t ways = 0;
    uint32_t before = 0;
    uint32_t after = 0;
    uint32_t writeMask = 0;
    uint32_t route[2] = {0, 0};
};

static inline uint32_t zornLlccRd32(IOVirtualAddress base, uint32_t offset)
{
    return *reinterpret_cast<const volatile uint32_t *>(base + offset);
}

static inline void zornLlccWr32(IOVirtualAddress base, uint32_t offset, uint32_t value)
{
    *reinterpret_cast<volatile uint32_t *>(base + offset) = value;
}

static OSSharedPtr<IOMemoryMap> zornMapLlccMmio26(uint64_t phys, uint64_t bytes, bool writable = false)
{
    OSSharedPtr<IOMemoryDescriptor> desc(
        IOMemoryDescriptor::withPhysicalAddress(phys, bytes, writable ? kIODirectionInOut : kIODirectionOut),
        OSNoRetain);
    if (!desc) return nullptr;
    return OSSharedPtr<IOMemoryMap>(
        desc->createMappingInTask(kernel_task, 0, kIOMapAnywhere | kIOMapInhibitCache),
        OSNoRetain);
}

static void zornActivateGpuLlccSlice26(ZornGpuLlccState26 &state, ZornGpuLlccSlice26 client)
{
    constexpr uint64_t base = 0x25000000ull, broadcast = 0x25800000ull;
    const unsigned slice = static_cast<unsigned>(client);
    const bool walk = client == ZornGpuLlccSlice26::TableWalk;
    const unsigned capacityKiB = walk ? 512u : 3096u;
    const unsigned attr = (capacityKiB * 1024u / 4u / 64u) << 16 | (1u << 4) | (walk ? (1u << 3) : 0u);
    state.stage = 1;
    auto common = zornMapLlccMmio26(base + 0x34000u, 0x1000u);
    if (!common) return;
    state.version = zornLlccRd32(common->getVirtualAddress(), 0);
    state.banks = zornLlccRd32(common->getVirtualAddress(), 0xc) >> 28;
    if ((state.version >> 24) != 5u || state.banks != 4u) return;

    OSSharedPtr<IOMemoryMap> states[4], configs[4];
    bool active = true;
    unsigned emptyBanks = 0;
    const unsigned bit = 1u << slice;
    constexpr unsigned regs[] = {0xf00, 0xf0c, 0xf10, 0xf14, 0xf18, 0xf1c,
                                 0xf20, 0xf24, 0xf28, 0xf30, 0xf2c};
    constexpr unsigned count = sizeof(regs) / sizeof(regs[0]);
    uint32_t original[count]{}, wanted[count]{};
    for (unsigned idx = 0; idx < 4u; ++idx) {
        state.bank = idx;
        configs[idx] = zornMapLlccMmio26(base + idx * 0x200000ull + 0x21000u, 0x1000u);
        states[idx] = zornMapLlccMmio26(base + idx * 0x200000ull + slice * 4096u, 0x1000u);
        if (!configs[idx] || !states[idx]) return;
        const auto cfg = configs[idx]->getVirtualAddress();
        state.config = zornLlccRd32(cfg, 4u + slice * 8u);
        state.ways = zornLlccRd32(cfg, 0x100u + slice * 4u);
        state.before = zornLlccRd32(states[idx]->getVirtualAddress(), 4u);
        state.offset = slice * 8u;
        state.observed = zornLlccRd32(cfg, state.offset);
        if (state.observed || ((state.before & 3u) != 1u && (state.before & 3u) != 2u)) return;
        const bool empty = !state.config && !state.ways && (state.before & 3u) == 2u;
        if (empty) ++emptyBanks;
        else if (state.config != attr || state.ways != 0xffffffu) return;
        for (unsigned regIdx = 0; regIdx < count; ++regIdx) {
            state.offset = regs[regIdx];
            state.observed = zornLlccRd32(cfg, regs[regIdx]);
            if ((state.observed == UINT32_MAX && regs[regIdx] != 0xf30u) ||
                (idx && original[regIdx] != state.observed)) return;
            original[regIdx] = state.observed;
            wanted[regIdx] = (!walk && regs[regIdx] == 0xf2cu) ? (state.observed | bit) : (state.observed & ~bit);
            if (!empty && state.observed != wanted[regIdx]) return;
        }
        state.writeMask = original[count - 1];
        active &= (state.before & 3u) == 1u;
    }

    if (emptyBanks) {
        if (emptyBanks != 4u) return;
        auto config = zornMapLlccMmio26(broadcast + 0x21000u, 0x1000u, true);
        if (!config) return;
        const auto cfg = config->getVirtualAddress();
        for (unsigned regIdx = 0; regIdx < count; ++regIdx) {
            state.offset = regs[regIdx];
            state.observed = zornLlccRd32(cfg, regs[regIdx]);
            if (state.observed != original[regIdx]) return;
        }
        zornLlccWr32(cfg, 4u + slice * 8u, attr);
        zornLlccWr32(cfg, 0x100u + slice * 4u, 0xffffffu);
        for (unsigned regIdx = 0; regIdx < count; ++regIdx)
            if (original[regIdx] != wanted[regIdx]) zornLlccWr32(cfg, regs[regIdx], wanted[regIdx]);
        __asm__ volatile("dsb sy" ::: "memory");
        bool verified = true;
        for (auto &bank : configs) {
            const auto at = bank->getVirtualAddress();
            state.config = zornLlccRd32(at, 4u + slice * 8u);
            state.ways = zornLlccRd32(at, 0x100u + slice * 4u);
            state.writeMask = zornLlccRd32(at, 0xf2cu);
            verified &= (state.config == attr && state.ways == 0xffffffu);
            for (unsigned regIdx = 0; regIdx < count; ++regIdx) {
                state.offset = regs[regIdx];
                state.observed = zornLlccRd32(at, regs[regIdx]);
                if (state.observed != wanted[regIdx]) { verified = false; break; }
            }
            if (!verified) break;
        }
        if (!verified) {
            for (unsigned regIdx = 0; regIdx < count; ++regIdx)
                if (original[regIdx] != wanted[regIdx]) zornLlccWr32(cfg, regs[regIdx], original[regIdx]);
            zornLlccWr32(cfg, 0x100u + slice * 4u, 0);
            zornLlccWr32(cfg, 4u + slice * 8u, 0);
            __asm__ volatile("dsb sy" ::: "memory");
            return;
        }
    }

    state.stage = 2;
    if (!active) {
        auto control = zornMapLlccMmio26(broadcast + slice * 4096u, 0x1000u, true);
        if (!control) return;
        const auto addr = control->getVirtualAddress();
        zornLlccWr32(addr, 0u, 3u);
        __asm__ volatile("dsb sy" ::: "memory");
        zornLlccWr32(addr, 0u, 2u);
        __asm__ volatile("dsb sy" ::: "memory");
        for (unsigned us = 0; us < 100u; ++us) {
            active = true;
            for (auto &stMap : states) {
                state.after = zornLlccRd32(stMap->getVirtualAddress(), 4u);
                active &= ((state.after & 0x13u) == 0x11u);
            }
            if (active) break;
            IODelay(1);
        }
        if (!active) return;
        zornLlccWr32(addr, 8u, 1u);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    state.stage = 3;
}

static void zornConfigureGpuLlcc26(void *ctx,
    int (*rd)(void *, uint32_t, uint32_t *),
    int (*wr)(void *, uint32_t, uint32_t))
{
    ZornGpuLlccState26 gfx{};
    ZornGpuLlccState26 htw{};
    zornActivateGpuLlccSlice26(gfx, ZornGpuLlccSlice26::Graphics);
    zorn_gpu_llcc_diag[0] = gfx.stage;
    zorn_gpu_llcc_diag[2] = gfx.version;
    zorn_gpu_llcc_diag[3] = gfx.before;
    if (gfx.stage != 3u) return;

    constexpr uint32_t slice = static_cast<uint32_t>(ZornGpuLlccSlice26::Graphics);
    constexpr uint32_t kGbifScacheCntl0 = 0x3d0f004u;
    constexpr uint32_t kGbifScacheCntl1 = 0x3d0f008u;
    const uint32_t route0 = (slice << 10) | (1u << 8);
    const uint32_t route1 = slice * 0x2108421u;
    uint32_t prev0 = 0, prev1 = 0;
    if (rd(ctx, kGbifScacheCntl0, &prev0) || rd(ctx, kGbifScacheCntl1, &prev1) ||
        prev0 == UINT32_MAX || prev1 == UINT32_MAX) {
        return;
    }
    if (wr(ctx, kGbifScacheCntl1, route1) || wr(ctx, kGbifScacheCntl0, route0) ||
        rd(ctx, kGbifScacheCntl0, &gfx.route[0]) || rd(ctx, kGbifScacheCntl1, &gfx.route[1]) ||
        gfx.route[0] != route0 || gfx.route[1] != route1) {
        (void)wr(ctx, kGbifScacheCntl0, prev0);
        (void)wr(ctx, kGbifScacheCntl1, prev1);
        return;
    }
    gfx.stage = 4u;
    zorn_gpu_llcc_diag[0] = gfx.stage;
    zorn_gpu_llcc_diag[4] = gfx.route[0];
    zorn_gpu_llcc_diag[5] = gfx.route[1];

    zornActivateGpuLlccSlice26(htw, ZornGpuLlccSlice26::TableWalk);
    zorn_gpu_llcc_diag[1] = htw.stage;
}

} // namespace
