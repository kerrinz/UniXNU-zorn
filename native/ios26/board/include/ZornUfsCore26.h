// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#ifndef IOKIT_ENABLE_SHARED_PTR
#define IOKIT_ENABLE_SHARED_PTR
#endif
#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include "RootDiagnostics.h"

// Internal source boundary only, never an ownership/accessor API. The actual
// retained producer owns these same resources and must exclude teardown.
// Default state is unprepared, with no successful mapping or backing.
namespace ZornUfsCore26 {
struct Host {
	OSSharedPtr<IOMemoryMap> hcMap, smmuMap;
	uintptr_t hc = 0;
	OSSharedPtr<IOBufferMemoryDescriptor> dma;
	uint8_t *virt = nullptr;
	uint64_t phys = 0;
	IOLock *lock = nullptr;
	bool ready = false;
	bool poisoned = false;
	uintptr_t smmu = 0, cb = 0;
};
extern Host gHost;
extern UfsRootDiagnostics gRootDiagnostic;
extern unsigned gZornDataMode;
extern bool gZornDataOpened;
extern bool gLogEnabled;
extern bool gLogArmed;
extern bool gRecoveryArmed;
extern uint32_t gLogLba;
extern uint32_t gMiscLba;
extern uint32_t gLogBlocks;
IOReturn read4k(uint8_t lun, uint64_t lba, uint32_t blocks, void *dst);
}
