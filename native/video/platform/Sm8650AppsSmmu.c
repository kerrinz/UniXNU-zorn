/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "Sm8650AppsSmmu.h"
#include <stdbool.h>
#include <string.h>
#ifdef KERNEL
#include <sys/errno.h>
#else
#include <errno.h>
#endif

static uint32_t rd(const struct sm8650_apps_smmu_io *io, uint32_t o) { return io->read(io->context, o); }
static void wr(const struct sm8650_apps_smmu_io *io, uint32_t o, uint32_t v) { io->write(io->context, o, v); }

int sm8650_apps_smmu_pick(const struct sm8650_apps_smmu_io *io, const uint16_t *sids, unsigned count,
                          struct sm8650_apps_smmu_domain *out)
{
    if (!io || !sids || !count || count > 8 || !out) return -EINVAL;
    memset(out, 0, sizeof *out);

    const uint32_t id0 = rd(io, 0x20u);
    const uint32_t id1 = rd(io, 0x24u);
    const uint32_t id2 = rd(io, 0x28u);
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
        const uint32_t smr = rd(io, 0x800u + 4u * i);
        if (!(smr & 0x80000000u)) {
            if (found_slots < count) free_slots[found_slots++] = i;
            continue;
        }
        const uint32_t mask = (smr >> 16) & 0x7fffu;
        const uint32_t s2cr = rd(io, 0xc00u + 4u * i);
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

    int chosen_bank = -1;
    /* Scan top-down below bank[banks-1..], skipping bank 0 just in case TZ/hyp reserves low banks. */
    for (int b = (int)banks - 1; b >= 1; --b) {
        if (bank_busy[b]) continue;
        const uint32_t cb_off = (pages + (unsigned)b) * 4096u;
        const uint32_t sctlr = rd(io, cb_off);
        const uint32_t cbar = rd(io, 0x1000u + 4u * (unsigned)b);
        if ((sctlr & 1u) == 0u && ((cbar >> 16) & 3u) != 2u) {
            chosen_bank = b;
            break;
        }
    }
    if (chosen_bank < 0) return -ENOSPC;

    /* Pick a deterministic non-zero 8-bit ASID matching bank + 0x40 (avoiding TZ/display/wifi ASIDs). */
    out->id2 = id2;
    out->bank = (unsigned)chosen_bank;
    out->asid = 0x40u + (unsigned)chosen_bank;
    out->count = count;
    for (unsigned s = 0; s < count; ++s) {
        out->sid[s] = sids[s];
        out->slot[s] = (uint16_t)free_slots[s];
    }
    return 0;
}

int sm8650_apps_smmu_route(const struct sm8650_apps_smmu_io *io, const struct sm8650_apps_smmu_domain *d)
{
    if (!io || !d || !d->count || d->count > 8u) return -EINVAL;
    for (unsigned s = 0; s < d->count; ++s) {
        const uint32_t s2cr_off = 0xc00u + 4u * d->slot[s];
        const uint32_t smr_off = 0x800u + 4u * d->slot[s];
        wr(io, s2cr_off, d->bank & 0xffu);
        if ((rd(io, s2cr_off) & 0xffu) != (d->bank & 0xffu)) return -EIO;
        const uint32_t smr_val = 0x80000000u | (d->sid[s] & 0x7fffu);
        wr(io, smr_off, smr_val);
        if (rd(io, smr_off) != smr_val) return -EIO;
    }
    return 0;
}
