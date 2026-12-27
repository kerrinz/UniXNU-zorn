// SPDX-License-Identifier: BSD-2-Clause-Patent
// DirectSubmit is a friend of the VM. No new fields in the pinned VM ABI.
// Only after commit, while the issuer and namespace hold still cover all
// imported objects. Count distinct targets, not duplicate handles.
if (__atomic_load_n(&zorn_bench_epoch, __ATOMIC_ACQUIRE) & 1u) {
    const void *firstTarget = nullptr;
    bool unmatched = false, several = false;
    for (size_t i = vm_->nextWritableImport(0); i < vm_->objects_; i = vm_->nextWritableImport(i+1)) {
        const auto *surface = vm_->mappings_[i].surface246;
        if (!surface) unmatched = true;
        else if (!firstTarget) firstTarget = surface;
        else if (surface != firstTarget) several = true;
    }
    if (firstTarget) {
        for (size_t i = vm_->nextWritableImport(0); i < vm_->objects_; i = vm_->nextWritableImport(i+1))
            if (auto *surface = vm_->mappings_[i].surface246)
                zorn26_surface_submit(surface, value, unmatched, several);
    }
}
