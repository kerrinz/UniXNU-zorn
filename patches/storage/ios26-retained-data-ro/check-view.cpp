// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornRetainedDataView26.h"
#include "SeedDisk.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
struct Archive {
    FILE *file;
    bool fail = false;

    bool read(uint64_t block, uint32_t count, void *out)
    {
        return !fail && fseeko(file, block * persist::kBlock, SEEK_SET) == 0 &&
            fread(out, persist::kBlock, count, file) == count;
    }
    bool write(uint64_t, uint32_t, const void *) { assert(false); return false; }
    bool sync() { assert(false); return false; }
};

struct Allocate {
    uint8_t *allocate() { return new uint8_t[persist::kBlock]; }
};
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> packed((std::istreambuf_iterator<char>(input)), {});
    uint64_t nonzero = 0;
    assert(seedCountNonzero(packed.data(), packed.size(), &nonzero));
    std::vector<uint64_t> indices(nonzero);
    std::vector<uint8_t *> pages(nonzero);
    using namespace ZornRetainedData26;
    SeedDisk disk{};
    disk.index = indices.data();
    disk.page = pages.data();
    disk.bytes = LogicalBlocks * BlockBytes;
    disk.capacity = nonzero;
    Allocate allocate;
    assert(seedImportSparse(disk, packed.data(), packed.size(), allocate));

    Archive backing{fopen(argv[2], "rb")};
    auto *expected = fopen(argv[3], "rb");
    assert(backing.file && expected);
    std::vector<uint8_t> bits((MetadataBlocks - 1) * BlockBytes);
    persist::Overlay overlay{};
    assert(overlay.open(backing, LogicalBlocks, SeedIdentity, true, bits.data()) == persist::Open::Resumed);
    const View<SeedDisk> view{overlay, disk};
    uint8_t scratch[BlockBytes];
    std::array<uint8_t, BlockBytes * 3> read{}, oracle{};
    const auto compare = [&](uint64_t offset, uint32_t bytes) {
        assert(view.read(offset, read.data(), bytes, backing, scratch));
        assert(fseeko(expected, offset, SEEK_SET) == 0 && fread(oracle.data(), 1, bytes, expected) == bytes);
        assert(memcmp(read.data(), oracle.data(), bytes) == 0);
    };
    uint64_t checked = 0;
    for (uint64_t i = 0; i < LogicalBlocks; ++i) {
        if (overlay.has(i)) {
            compare(i * BlockBytes, BlockBytes);
            ++checked;
        }
    }
    for (uint64_t i = 0; i < disk.count; ++i) compare(disk.index[i] * BlockBytes, BlockBytes);
    const uint64_t end = LogicalBlocks * BlockBytes;
    compare(4095, 8194);
    compare(end - 19, 19);
    assert(view.read(end, nullptr, 0, backing, scratch));
    assert(!view.read(end, read.data(), 1, backing, scratch));
    assert(!view.read(UINT64_MAX, read.data(), 1, backing, scratch));
    backing.fail = true;
    assert(overlay.has(0) && !view.read(0, read.data(), 8, backing, scratch));
    fclose(expected);
    fclose(backing.file);
    for (auto *page : pages) delete[] page;
    printf("Verified %llu overlay pages, seed pages, partial reads and failure handling\n",
           static_cast<unsigned long long>(checked));
}
