/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
// Explicit unselected software compatibility profile,reusing houji direct
// host registers. These are NOT observed fuses/LLCC/provider/TEE capabilities.
// No LLCC slice is configured by this private profile;GPU SCACHE must already
// be exactly bypassed. LPAC commands and preemption remain disabled;TSB uses
// original Linux/houji untrusted0base/0size. No TRUST_CNTL or PAS is bypassed.
enum class ZornGen7GpuRegisterProfile26 : uint32_t {DirectHostNoLlccNoLpacNoPreemptUntrustedTsb=1};
struct ZornGen7GpuRegisterAuthority26 {
    void *cookie=nullptr;
    // Genuine retained owner authorizes the complete GPU/GMU/AO register,
    // power/HWCG/security configuration and CPU record publication window.
    // It keeps CP disabled and excludes GPU/CPU/firmware/LLCC competitors,
    // holds all actual resources and explicitly accepts this software profile.
    // Matching before registers,DT or prior OOB/bank grants do not grant it.
    int (*acquireExclusiveGpuRegisterConfiguration)(void *,IOService &actualGpu,IOMemoryDescriptor &actualGpuResource,
        IOService &actualGmu,IOMemoryDescriptor &actualGmuResource,IOMemoryDescriptor &actualCode,
        const uint32_t (&actualScacheBefore)[2],ZornGen7GpuRegisterProfile26)=nullptr;
};
