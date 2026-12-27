/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_REGISTER_CONFIG_H
#define ZORN_GEN7_REGISTER_CONFIG_H
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7RegisterConfig {
enum class KnownState : uint32_t { Unknown, No, Yes };
enum class SourceLayout : uint32_t { Unknown, Gen7Log64KiB, Gen7HwschedLog64KiB=Gen7Log64KiB };
struct Region {
    volatile void *mapped;
    size_t bytes;
    uint32_t source_word_origin;
};
struct Inputs {
    Region gmu, gpu;
    volatile int32_t *shared_cm3_fault;
    uint32_t hfi_table_gmu_address, vrb_gmu_address;
    uint32_t log_gmu_address, retained_log_wptr, source_gpurev;
    uint64_t actual_log_backing_bytes;
    KnownState vrb_present, bcl_enabled;
    SourceLayout source_layout;
    // Legacy source field retained for source/layout compatibility. This
    // configuration consumes no word in actual K80 gmu_ao_blk_dec0.
    Region gmu_ao;
};
enum class Assessment : uint32_t { InputUnavailable, UnsupportedLayout, StoresReturned };
struct Result { Assessment assessment; uint32_t register_stores_returned, shared_fault_cleared; };
// K80 actual kgsl_regmap/FDT resolves fence0x23b11 to ordinary GMU;
// gmu_ao_blk_dec0 is a distinct other range, not this fence's aperture.
// All actual inputs/preaccess/IRQ state and lifetimes still belong to owner.
// Gen7Log64KiB describes source register encoding, not a submission mode,
// CPU page size or authorization to use any source address or mapping.
Result Configure(const Inputs &);
struct Parameters {
    uint32_t hfi_table_gmu_address,vrb_gmu_address;
    uint32_t log_gmu_address,retained_log_wptr,source_gpurev;
    uint64_t actual_log_backing_bytes;
    KnownState vrb_present,bcl_enabled;
    SourceLayout source_layout;
};
// Checked native backend. validWord only inspects frozen actual mappings;
// read/write must retain independent real access checks and ordered I/O.
// clearSharedCm3Fault must operate on the SAME actual GMU IRQ owner's shared
// atomic state; never substitute a local word or SMMU fault latch. No ready
// peer, address provider, backing or successful callback is supplied here.
struct CheckedAccess {
    void *cookie=nullptr;
    bool (*validWord)(void *,uint32_t)=nullptr;
    int (*read32)(void *,uint32_t,uint32_t *)=nullptr;
    int (*write32)(void *,uint32_t,uint32_t)=nullptr;
    int (*clearSharedCm3Fault)(void *)=nullptr;
};
struct CheckedResult {
    Result source{Assessment::InputUnavailable,0,0};
    bool access_status_available=false;
    int last_access_status=0;
};
// Preflight every consumed word before the first side effect. Actual access
// refusal stops immediately with its raw transport/guard status and returned
// store count; no rollback/reset/retry or hardware acknowledgement is inferred.
CheckedResult ConfigureChecked(const Parameters &,const CheckedAccess &);
}
#endif
