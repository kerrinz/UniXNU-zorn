// SPDX-License-Identifier: BSD-2-Clause-Patent
// Inside DirectClient::submitBatch. Legacy Method 5 must never consume
// stale data left in the per-client 128-entry request by a previous batch.
ZornScopedImports26::Scope imports{};
if (!ZornScopedImports26::inspect(*request, [&](uint64_t handle, bool write, void *&surface) {
    auto *entry = find(handle);
    if (!entry || !entry->imported || !entry->mapped_state || entry->unreleasable || !vm_) return false;
    auto *mapping = vm_->find(entry->mapped);
    if (!mapping || mapping->memory != &entry->memory || mapping->iova != entry->iova ||
        (write && !(mapping->permissions & ZornSmmuSparse4KWrite))) return false;
    surface = mapping->surface246;
    if (write && !surface && zorn26_vm_is_disjoint_scanout(vm_, entry->mapped))
        surface = reinterpret_cast<void *>(ZornScopedImports26::DisjointNonScanout);
    return true;
}, imports)) return kIOReturnBadArgument;
