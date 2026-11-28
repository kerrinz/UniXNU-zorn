/* SPDX-License-Identifier: BSD-2-Clause-Patent */
// Host regression with real SHA-256 and the production verified read helper.
#include <cassert>
#include <cstring>
#include <openssl/sha.h>
#include "ZornVerifiedRootRead26.h"

using namespace ZornVerifiedRootRead26;

int main()
{
    auto hash = [](const void *input, size_t size, uint8_t *out) {
        assert(SHA256(static_cast<const uint8_t *>(input), size, out));
    };
    uint8_t original[2 * GroupBytes]{};
    uint8_t scratch[GroupBytes];
    uint8_t replacement[BlockBytes]{};
    constexpr auto pages = GroupBytes / BlockBytes;
    replacement[0] = 17;
    original[GroupBytes] = 31;
    uint8_t effective[GroupBytes]{};
    memcpy(effective + (pages - 1) * BlockBytes, replacement, BlockBytes);
    uint8_t table[2 * DigestBytes];
    hash(effective, GroupBytes, table);
    hash(original + GroupBytes, GroupBytes, table + DigestBytes);
    uint8_t digest[DigestBytes];
    hash(table, sizeof(table), digest);
    Groups root;
    unsigned reads = 0;
    auto read = [&](uint64_t block, size_t count, uint8_t *out) {
        assert(block < 2 * pages && count == pages);
        ++reads;
        memcpy(out, original + block * BlockBytes, count * BlockBytes);
        return true;
    };
    auto overlay = [&](uint64_t block, const uint8_t *page) {
        if (block != pages - 1) return page;
        return *page == 0 ? static_cast<const uint8_t *>(replacement) : nullptr;
    };

    assert(!root.page(0, read, overlay, hash) && reads == 0);
    assert(!root.open(table, sizeof(table), GroupBytes, digest, scratch, hash));
    table[0] ^= 1;
    assert(!root.open(table, sizeof(table), sizeof(original), digest, scratch, hash));
    table[0] ^= 1;
    assert(root.open(table, sizeof(table), sizeof(original), digest, scratch, hash));
    assert(root.page(pages - 1, read, overlay, hash)[0] == 17 && reads == 1);
    assert(root.page(0, read, overlay, hash)[0] == 0 && reads == 1);
    assert(root.page(pages, read, overlay, hash)[0] == 31 && reads == 2);
    assert(!root.page(2 * pages, read, overlay, hash) && reads == 2);

    original[(pages - 1) * BlockBytes] = 1;
    assert(!root.page(0, read, overlay, hash) && reads == 3);
    original[(pages - 1) * BlockBytes] = 0;
    original[0] = 1;
    assert(!root.page(0, read, overlay, hash) && reads == 4);
    original[0] = 0;
    auto failedRead = [](uint64_t, size_t, uint8_t *) { return false; };
    assert(!root.page(0, failedRead, overlay, hash));
    assert(root.page(0, read, overlay, hash)[0] == 0 && reads == 5);
    replacement[0] = 18;
    assert(root.page(pages, read, overlay, hash)[0] == 31 && reads == 6);
    assert(!root.page(0, read, overlay, hash) && reads == 7);
}
