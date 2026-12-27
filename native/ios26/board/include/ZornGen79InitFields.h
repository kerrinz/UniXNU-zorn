/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>
namespace ZornGen7ColdBoot {
class CxScmSession;
// Shared source/init inputs; this definition selects no submission backend.
// DDR and hub cells belong to the actual retained native owner. Their source
// metadata, references and clock state confer no physical access or lease.
// A missing secure-session input remains missing; a metadata-only instance
// cannot admit any secure operation or complete the whole device init.
struct ActualGen79InitFields {
    const unsigned long *const core_features;
    const uint64_t core_hub_frequency_hz;
    const uint32_t core_highest_bank_bit, core_noc_timeout_us, core_bcl_data;
    const volatile int32_t *const ddr_type;
    volatile uint64_t *const hub_frequency;
    const CxScmSession *const cx_scm_session = nullptr;
};
}
