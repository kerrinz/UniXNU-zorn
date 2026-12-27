// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOMemoryDescriptor.h>
// Actual independent epoch/access policy and callback storage/code lifetime
// are mandatory. The mapping owner supplies neither a successful policy nor
// rights from descriptor extents or source metadata.
struct ZornGen7OperationGuard26 {
    void *cookie = nullptr;
    int (*admitMap)(void *, IOMemoryDescriptor &, uint64_t, size_t) = nullptr;
    int (*admitAccess)(void *, IOMemoryDescriptor &, uint32_t,
                       unsigned widthBytes, bool write,
                       uint64_t requestedWriteValue) = nullptr;
    int (*observeAccess)(void *, IOMemoryDescriptor &, uint32_t,
                         unsigned widthBytes, bool write,
                         uint64_t actualValue) = nullptr;
};
