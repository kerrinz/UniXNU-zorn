// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "houji_native_full_host_graph.h"
class ZornGen7SmmuDomain26;
class HoujiFullHostNativeMemory;class NativeAdrenoMemory;
bool ZornGen7ValidateOwnedGpuCode26(const NativeAdrenoMemory &actualOwnedCode);
bool ZornGen7ValidateConfiguredGpuCode26(const NativeAdrenoMemory &actualOwnedCode);
class OSObject;
#include <IOKit/IOReturn.h>
// Binds the original immutable image to the actual private native-memory owner.
IOReturn ZornGen7SeedFirmwareAssets26(ZornGen7SmmuDomain26 &,
    const HoujiFullHostNativeMemory &,OSObject &);

// Bind only the actual retained K80 firmware bytes to the reused graph.
// Caller first initializes stable storage with fhg_init and genuine owner ops.
// No allocator, address, CPU/GPU page geometry, or publication policy is chosen
// here. Original fhg_prepare validates state/inputs and propagates its result.
// This is an unselected source boundary, not firmware authentication or startup.
int ZornGen7PrepareFirmwareAssets26(FhgStorage &storage, uint32_t &code);
