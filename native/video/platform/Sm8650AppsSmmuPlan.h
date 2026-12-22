/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include "Sm8650AppsSmmu.h"
#include <stdbool.h>
#include <string.h>
#ifdef KERNEL
#include <sys/errno.h>
#else
#include <errno.h>
#endif

// Read-only snapshot. A second output requests one bank per SID.
// Callers must serialize and recheck before programming either stream.
static inline int sm8650_apps_smmu_plan_available(const struct sm8650_apps_smmu_io *io, const uint16_t *sids, unsigned count,
                          struct sm8650_apps_smmu_domain *out,
                          struct sm8650_apps_smmu_domain *second, const bool *excluded)
{
    if (!io || !io->read || !sids || !count || count > 8 || !out ||
        (second && (count != 2 || second == out || sids[0] == sids[1]))) return -EINVAL;
    memset(out, 0, sizeof *out);
    if (second) memset(second, 0, sizeof *second);

    const uint32_t id0 = io->read(io->context, 0x20u);
    const uint32_t id1 = io->read(io->context, 0x24u);
    const uint32_t id2 = io->read(io->context, 0x28u);
    unsigned smr_count = id0 & 0xffu;
    if (smr_count > 128u) smr_count = 128u;
    const unsigned banks = id1 & 0xffu;
    const unsigned pages = 1u << (((id1 >> 28) & 7u) + 1u);
    if (!(id0 & (1u << 30)) || !(id2 & (1u << 12)) || !smr_count || banks < 2u || banks > 128u ||
        (pages + banks) * 4096u > SM8650_APPS_SMMU_SIZE)
        return -ENOTSUP;

    bool bank_busy[128] = {false};
    unsigned free_slots[8];
    unsigned found_slots = 0;

    for (unsigned s = 0; s < count; ++s) out->slot[s] = 0xffffu;

    for (unsigned i = 0; i < smr_count; ++i) {
        const uint32_t smr = io->read(io->context, 0x800u + 4u * i);
        if (!(smr & 0x80000000u)) {
            if (found_slots < count) free_slots[found_slots++] = i;
            continue;
        }
        const uint32_t mask = (smr >> 16) & 0x7fffu;
        const uint32_t s2cr = io->read(io->context, 0xc00u + 4u * i);
        if (((s2cr >> 16) & 3u) == 0u) {
            const unsigned cb = s2cr & 0xffu;
            if (cb < banks) bank_busy[cb] = true;
        }
        /* Reject if an active SMR already matches one of our target SIDs with a conflicting mask/config. */
        for (unsigned s = 0; s < count; ++s) {
            if (((smr ^ sids[s]) & 0x7fffu & ~mask) == 0u) return -EBUSY;
        }
    }
    if (found_slots < count) return -ENOSPC;

    int chosen_bank = -1, second_bank = -1;
    /* Scan top-down below bank[banks-1..], skipping bank 0 just in case TZ/hyp reserves low banks. */
    for (int b = (int)banks - 1; b >= 1; --b) {
        if (bank_busy[b] || (excluded && excluded[b])) continue;
        const uint32_t cb_off = (pages + (unsigned)b) * 4096u;
        const uint32_t sctlr = io->read(io->context, cb_off);
        const uint32_t cbar = io->read(io->context, 0x1000u + 4u * (unsigned)b);
        if ((sctlr & 1u) == 0u && ((cbar >> 16) & 3u) != 2u) {
            if (chosen_bank < 0) chosen_bank = b;
            else second_bank = b;
            if (!second || second_bank >= 0) break;
        }
    }
    if (chosen_bank < 0 || (second && second_bank < 0)) return -ENOSPC;

    /* Pick a deterministic non-zero 8-bit ASID matching bank + 0x40 (avoiding TZ/display/wifi ASIDs). */
    for (unsigned i = 0; i < (second ? 2u : 1u); ++i) {
        struct sm8650_apps_smmu_domain *d = i ? second : out;
        d->id2 = id2;
        d->bank = (unsigned)(i ? second_bank : chosen_bank);
        d->asid = 0x40u + d->bank;
        d->count = second ? 1u : count;
        for (unsigned j = 0; j < d->count; ++j) {
            d->sid[j] = sids[i+j];
            d->slot[j] = (uint16_t)free_slots[i+j];
        }
    }
    return 0;
}

static inline int sm8650_apps_smmu_plan(const struct sm8650_apps_smmu_io *io,
        const uint16_t *sids, unsigned count, struct sm8650_apps_smmu_domain *out,
        struct sm8650_apps_smmu_domain *second)
{
    return sm8650_apps_smmu_plan_available(io,sids,count,out,second,NULL);
}
