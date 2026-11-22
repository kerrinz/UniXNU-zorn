// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include "ZornHfsImage26.h"
#include "ZornRootReadOverlay447.h"
#include "ZornRootWindow26.h"
#include "ZornRootReadPages447.inc"

namespace Overlay = ZornRootReadOverlay447;
constexpr size_t Count = sizeof(Overlay::CompiledPages.blocks) / sizeof(uint32_t);
using Block = std::array<uint8_t, Overlay::BlockBytes>;
static std::array<std::array<Block, 2>, Count> disk;

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *receipt = std::fopen(argv[1], "rb");
    assert(receipt);
    assert(std::fread(disk.data(), sizeof(disk), 1, receipt) == 1);
    assert(std::fgetc(receipt) == EOF && !std::ferror(receipt));
    std::fclose(receipt);

    const auto &overlay = Overlay::CompiledPages;
    assert(overlay.within(ZornHfsImage26::Blocks));
    assert(!overlay.within(overlay.blocks[Count - 1]));
    size_t requested = 0;
    Block scratch{};
    const auto read = [&](uint32_t block, uint8_t *out) {
        assert(requested < Count && block == overlay.blocks[requested]);
        std::memcpy(out, disk[requested++][0].data(), scratch.size());
        return true;
    };
    assert(overlay.verify(read, scratch.data()) && requested == Count);
    for (size_t i = 0; i < Count; ++i) {
        auto fetched = disk[i][0];
        const auto *mapped = overlay.select(overlay.blocks[i], fetched.data());
        assert(mapped && mapped != fetched.data());
        assert(std::memcmp(mapped, disk[i][1].data(), fetched.size()) == 0);
        assert(fetched == disk[i][0]);
        assert(std::memcmp(mapped + fetched.size() - 19, disk[i][1].data() + fetched.size() - 19, 19) == 0);
        fetched[fetched.size() - 1] ^= 1;
        assert(!overlay.select(overlay.blocks[i], fetched.data()));
    }
    assert(overlay.select(uint64_t(1) << 32, scratch.data()) == scratch.data());
    for (uint32_t block = 0; block <= overlay.blocks[Count - 1]; ++block) {
        if (overlay.select(block, scratch.data()) == scratch.data()) break;
        assert(block != overlay.blocks[Count - 1]);
    }
    assert(overlay.blocks[0] == 0);
    assert(ZornHfsImage26::header(disk[0][0].data(), scratch.size()));
    assert(ZornHfsImage26::header(disk[0][1].data(), scratch.size()));

    size_t failedRequests = 0;
    assert(!overlay.verify([&](uint32_t, uint8_t *) { ++failedRequests; return false; }, scratch.data()));
    assert(failedRequests == 1);
    requested = 0;
    disk[Count / 2][0][0] ^= 1;
    assert(!overlay.verify(read, scratch.data()) && requested == Count / 2 + 1);
    std::puts("PASS exact root pages, original header, scratch read failures, stale disk, unaffected reads, and replacement bytes");
}
