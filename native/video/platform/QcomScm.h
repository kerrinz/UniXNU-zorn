/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Secure channel manager (SMCCC) constants for SM8650 PIL/PAS calls. */
#ifndef ZORN_QCOM_SCM_H
#define ZORN_QCOM_SCM_H
#include <stdint.h>

#define QCOM_SCM_SVC_PIL 0x02u
#define QCOM_SCM_PAS_INIT_IMAGE 0x01u
#define QCOM_SCM_PAS_MEM_SETUP 0x02u
#define QCOM_SCM_PAS_AUTH_AND_RESET 0x05u
#define QCOM_SCM_PAS_SHUTDOWN 0x06u
#define QCOM_SCM_PAS_IS_SUPPORTED 0x07u
#define QCOM_SCM_VAL 0u
#define QCOM_SCM_RO 1u
#define QCOM_SCM_RW 2u
#define QCOM_SCM_INTERRUPTED 1
#define QCOM_SCM_V2_EBUSY (-12)

static inline uint32_t qcom_scm_fn(uint32_t svc, uint32_t cmd)
{
    return (1u << 30) /* SMC64 */ | (2u << 24) /* SiP */ | ((svc & 0xffu) << 8) | (cmd & 0xffu);
}

static inline uint32_t qcom_scm_args(unsigned count, unsigned t0, unsigned t1, unsigned t2, unsigned t3)
{
    return (count & 0xfu) | (t0 & 3u) << 4 | (t1 & 3u) << 6 | (t2 & 3u) << 8 | (t3 & 3u) << 10;
}

#endif
