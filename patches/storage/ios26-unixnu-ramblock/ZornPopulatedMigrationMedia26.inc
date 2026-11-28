// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included after the NativeRamBlock declaration in populated-Data controls only.
static const uint8_t zornMigrationRecords[] = {
#include "ZornMigrationRecords.inc"
};
static constexpr uint64_t migrationOverlayLimit = UINT64_C(1280) << 20;
#ifdef ZORN_MIGRATION_CATALOG26
#include "ZornMigrationCatalog26.h"
static ZornMigrationCatalog26::Observations migrationObservations;

extern "C" unsigned zorn26_migration_catalog_line(char *line, unsigned cap, unsigned transfer)
{
    return ZornMigrationCatalog26::format(migrationObservations, line, cap, transfer);
}
#endif

bool NativeRamBlock::migrationBase(uint32_t index, uint8_t *out)
{
    if (!overlay.active || !overlay.readOnly || index >= overlay.pages) return false;
    if (overlay.has(index)) {
        StoreOps store;
        return store.read(persist::pageBlock(overlay.pages, index), 1, out);
    }
    const auto *page = big.find(index);
    if (page) memcpy(out, page, 4096);
    else memset(out, 0, 4096);
    return true;
}

uint8_t *NativeRamBlock::allocateMigrationPage()
{
    if (sparse.resident >= migrationOverlayLimit) return nullptr;
    return static_cast<uint8_t *>(IOMallocZero(4096));
}

bool NativeRamBlock::importMigrationPages()
{
    sparse.bytes = big.bytes;
    sparse.pages = static_cast<uint8_t **>(IOMallocZero((sparse.bytes / 4096) * sizeof(*sparse.pages)));
    auto base = [this](uint32_t i, uint8_t *out) { return migrationBase(i, out); };
    auto allocate = [this]() { return allocateMigrationPage(); };
    auto verify = [](const uint8_t *page, const uint8_t *expected) {
        SHA256_CTX context;
        uint8_t digest[32];
        SHA256_Init(&context);
        SHA256_Update(&context, page, 4096);
        SHA256_Final(digest, &context);
        return memcmp(digest, expected, sizeof(digest)) == 0;
    };
    return ZornMigrationData::import(sparse, zornMigrationRecords, sizeof(zornMigrationRecords),
                                     stage, base, allocate, verify);
}

uint64_t NativeRamBlock::migrationIO(IOMemoryDescriptor *buffer, bool write,
                                     uint64_t offset, uint64_t bytes, bool &noMemory)
{
    struct Operations {
        NativeRamBlock &owner;
        IOMemoryDescriptor &buffer;
        uint8_t *allocate() { return owner.allocateMigrationPage(); }
        uint64_t read(uint64_t at, void *out, size_t n) { return buffer.readBytes(at, out, n); }
        uint64_t copy(uint64_t at, const void *in, size_t n) { return buffer.writeBytes(at, in, n); }
    } ops = {*this, *buffer};
    auto base = [this](uint32_t i, uint8_t *out) { return migrationBase(i, out); };
    ZornMigrationData::Error error;
    uint64_t done = ZornMigrationData::transfer(sparse, write, offset, bytes, stage, base, ops, error);
    noMemory = error == ZornMigrationData::Error::NoMemory;
#ifdef ZORN_MIGRATION_CATALOG26
    ZornMigrationCatalog26::recordIO(migrationObservations, sparse.resident,
        error != ZornMigrationData::Error::None, noMemory && sparse.resident >= migrationOverlayLimit);
#endif
    return done;
}
