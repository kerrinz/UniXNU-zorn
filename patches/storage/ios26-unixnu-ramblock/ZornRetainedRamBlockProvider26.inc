// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <pexpert/pexpert.h>
#include "ZornRetainedData26.h"

extern "C" IOReturn zorn26_open_retained_data();
extern "C" IOReturn zorn26_read_retained_data(uint64_t, uint32_t, void *);

extern "C" unsigned native_ufs_store_mode()
{
    unsigned selected = 0;
    return PE_parse_boot_argn("zorn26_retained_data_ro", &selected, sizeof(selected)) && selected == 1 ? 1 : 0;
}

extern "C" unsigned native_ufs_store_gpt_check()
{
    return native_ufs_store_mode() == 1 && zorn26_open_retained_data() == kIOReturnSuccess ? 0 : 1;
}

extern "C" int native_ufs_store_open(uint64_t blocks, uint64_t *first, const char **why)
{
    if (first) *first = 0;
    if (why) *why = "K80 retained read-only Data admission refused";
    if (blocks != ZornRetainedData26::WindowBlocks || native_ufs_store_gpt_check())
        return 0;
    if (first) *first = kZornUnixnuFirst + ZornRetainedData26::RelativeFirst;
    if (why) *why = "K80 retained Data metadata verified";
    return 1;
}

extern "C" int native_ufs_store_read(uint64_t relative, uint32_t blocks, void *out)
{
    return native_ufs_store_mode() == 1 && zorn26_read_retained_data(relative, blocks, out) == kIOReturnSuccess;
}

// This provider binds the retained iPadOS store exclusively in mode 1. In
// that mode RamBlock may read existing pages and must refuse persistent writes.
extern "C" int native_ufs_store_write(uint64_t, uint32_t, const void *) { return 0; }
extern "C" int native_ufs_store_sync() { return 0; }
