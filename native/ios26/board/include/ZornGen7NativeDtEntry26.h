/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <IOKit/IOService.h>
#include <libkern/c++/OSSharedPtr.h>
namespace ZornGen7NativeDtEntry26 {
// Actual XNU MakeReferenceTable produces plain IOService objects before any
// service-plane attachment. Such a DT entry is not an existing device-memory
// provider. This predicate permits only the original raw-entry promotion; it
// grants no resources, matching/binding state, mapping or hardware permission.
inline bool canPromote(IORegistryEntry &entry)
{
    OSSharedPtr<IORegistryEntry> parent(entry.copyParentEntry(gIOServicePlane),OSNoRetain);
    if(parent)return false;
    auto *service=OSDynamicCast(IOService,&entry);
    return !service || (service->getMetaClass()==IOService::metaClass && service->getState()==0);
}
}
