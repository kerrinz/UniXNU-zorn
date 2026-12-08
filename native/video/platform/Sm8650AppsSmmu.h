/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Dynamic APPS SMMU (0x15000000) context bank, ASID, and stream-match allocation for SM8650 Iris VPU. */
#ifndef SM8650_APPS_SMMU_H
#define SM8650_APPS_SMMU_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define SM8650_APPS_SMMU_BASE 0x15000000ULL
#define SM8650_APPS_SMMU_SIZE 0x00200000ULL

struct sm8650_apps_smmu_io {
    void *context;
    uint32_t (*read)(void *context, uint32_t offset);
    void (*write)(void *context, uint32_t offset, uint32_t value);
};

struct sm8650_apps_smmu_domain {
    uint32_t id2;
    unsigned bank;
    unsigned asid;
    unsigned count;
    uint16_t sid[8];
    uint16_t slot[8];
};

int sm8650_apps_smmu_pick(const struct sm8650_apps_smmu_io *io, const uint16_t *sids, unsigned count,
                          struct sm8650_apps_smmu_domain *out);
int sm8650_apps_smmu_route(const struct sm8650_apps_smmu_io *io, const struct sm8650_apps_smmu_domain *d);

#ifdef __cplusplus
}
#endif
#endif
