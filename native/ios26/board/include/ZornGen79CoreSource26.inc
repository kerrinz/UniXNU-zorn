/* SPDX-License-Identifier: GPL-2.0-only */
// Exact registered-source Gen7.9.1 init data; not queried capabilities, hardware geometry, or a submission-mode choice.
namespace ZornGen79CoreSource26 {
// adreno.h ADRENO_GPUREV_VALUE(7,9,1), selected by exact registered core.
constexpr uint32_t gpurev=0x070901u;
constexpr unsigned long features=0x2f79c6UL;
constexpr uint64_t hub_hz=200000000ULL;
constexpr uint32_t highest_bank_bit=16u,noc_timeout_us=0u,bcl_data=1u;
constexpr uint8_t digest[]={0x8c,0x37,0x12,0xd8,0x85,0x0a,0x3e,0xba,0x0c,0x53,0xd2,0x66,0xea,0x96,0x26,0x8f,0x3b,0x90,0x89,0x75,0xca,0xbe,0x9e,0x86,0x6b,0xcf,0x99,0x1d,0xbc,0xc8,0x38,0x2a};
bool admits(const uint8_t (&actual)[32]) {for(size_t i=0;i<32;++i)if(actual[i]!=digest[i])return false;return true;}
}
