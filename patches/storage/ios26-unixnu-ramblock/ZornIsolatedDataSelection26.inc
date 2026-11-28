// SPDX-License-Identifier: BSD-2-Clause-Patent
// A migration control owns a kernel-embedded seed and never opens a UFS Data window.
enum class ZornIsolatedDataStage : unsigned {
    Initial, StartEntered, ModeSelected, ProviderStarted, MemoryMapFound,
    ExclusiveSeed, SeedLayoutChecked, PageTableAllocated, SeedImported,
    SeedHashed, Ready, BSDDeviceResolved,
};

static unsigned zornIsolatedDataStage;

static void zorn26_isolated_data_advance(ZornIsolatedDataStage stage)
{
    __atomic_store_n(&zornIsolatedDataStage, static_cast<unsigned>(stage), __ATOMIC_RELEASE);
}

extern "C" unsigned zorn26_isolated_data_stage()
{
    return __atomic_load_n(&zornIsolatedDataStage, __ATOMIC_ACQUIRE);
}

extern "C" bool zorn26_isolated_data_selected()
{
    unsigned requested = 0;
    char rejected[16];
    return PE_parse_boot_argn("zorn26_migration_ram_data", &requested, sizeof(requested)) &&
        requested == 1 &&
        !PE_parse_boot_argn("zorn26_data_write", rejected, sizeof(rejected)) &&
        !PE_parse_boot_argn("zorn26_retained_data_ro", rejected, sizeof(rejected));
}

struct ZornMigrationPageAllocator {
    RamSparseDisk &disk;

    uint8_t *allocate()
    {
        // Bound resident Data pages independently of the logical HFSX size.
        if (disk.resident >= (UINT64_C(1280) << 20))
            return nullptr;
        return static_cast<uint8_t *>(IOMallocZero(4096));
    }
};

static bool zorn26_isolated_seed_identity(const RamSparseDisk &disk, uint8_t digest[32])
{
    const uint64_t pages = disk.resident / 4096;
    const size_t slots = pages ? pages : 1;
    SeedDisk view = {};
    view.bytes = disk.bytes;
    view.index = static_cast<uint64_t *>(IOMallocZero(slots * sizeof(*view.index)));
    view.page = static_cast<uint8_t **>(IOMallocZero(slots * sizeof(*view.page)));
    bool valid = view.index && view.page;
    if (valid) {
        for (uint64_t index = 0; index < disk.bytes / 4096; ++index) {
            if (!disk.pages[index]) continue;
            if (view.count == pages) {
                valid = false;
                break;
            }
            view.index[view.count] = index;
            view.page[view.count++] = disk.pages[index];
        }
        valid = valid && view.count == pages;
        if (valid) {
            SHA256_CTX context;
            seedIdentity(view, context,
                [](SHA256_CTX &c) { SHA256_Init(&c); },
                [](SHA256_CTX &c, const void *p, size_t n) { SHA256_Update(&c, p, n); },
                [](SHA256_CTX &c, uint8_t *out) { SHA256_Final(out, &c); }, digest);
        }
    }
    if (view.index) IOFree(view.index, slots * sizeof(*view.index));
    if (view.page) IOFree(view.page, slots * sizeof(*view.page));
    return valid;
}
