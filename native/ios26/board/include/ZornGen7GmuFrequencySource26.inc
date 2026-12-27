/* SPDX-License-Identifier: GPL-2.0-only */
// Exact cached K80/zorn FDT property projected into the new private native ADT.
// It supplies source input, not an observed applied frequency, voltage or lease.
namespace ZornGen7GmuFrequencySource26 {
constexpr uint32_t cells[]={260000000u,64u,625000000u,128u};
constexpr uint8_t native_bytes[]={0,73,127,15,64,0,0,0,64,190,64,37,128,0,0,0};
constexpr unsigned source_direct_firstboot_level=0; // gen7_gmu_first_boot
constexpr size_t count=2;
constexpr unsigned source_hwsched_firstboot_level=2u-1u; // kgsl_gmu_core.h GMU_MAX_PWRLEVELS-1
static_assert(count==2 && source_hwsched_firstboot_level<count,"Pinned GMU source capacity");
}
