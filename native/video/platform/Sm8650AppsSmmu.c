/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "Sm8650AppsSmmuPlan.h"

static uint32_t rd(const struct sm8650_apps_smmu_io *io, uint32_t o) { return io->read(io->context, o); }
static void wr(const struct sm8650_apps_smmu_io *io, uint32_t o, uint32_t v) { io->write(io->context, o, v); }

int sm8650_apps_smmu_pick(const struct sm8650_apps_smmu_io *io, const uint16_t *sids, unsigned count,
                          struct sm8650_apps_smmu_domain *out)
{
    return sm8650_apps_smmu_plan(io, sids, count, out, NULL);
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
