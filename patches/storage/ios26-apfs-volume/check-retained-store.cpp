// Host verifier for the K80 APFS installation seed and a split SHNGDATA store.
// The prefix holds the header and bitmap. The retained image supplies the page area.
#include "DirectDisk.h"
#include <CommonCrypto/CommonDigest.h>
#include <array>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using Page = std::array<uint8_t, persist::kBlock>;
constexpr uint64_t diskBytes = uint64_t{4} << 30;
constexpr uint64_t diskPages = diskBytes / persist::kBlock;

struct Store {
    int prefix, image;
    bool read(uint64_t block, uint32_t count, void *data) {
        const uint64_t first = persist::pageBlock(diskPages, 0);
        if (!count || block >= first + diskPages || count > first + diskPages - block) return false;
        const size_t length = size_t(count) * persist::kBlock;
        if (block < first) {
            return count <= first - block &&
                pread(prefix, data, length, block * persist::kBlock) == ssize_t(length);
        }
        return pread(image, data, length, (block - first) * persist::kBlock) == ssize_t(length);
    }
    bool write(uint64_t, uint32_t, const void *) { return false; }
    bool sync() { return false; }
};

struct ReadBuffer {
    std::vector<uint8_t> bytes;
    uint64_t read(uint64_t, void *, uint64_t) { return 0; }
    uint64_t copy(uint64_t at, const void *data, uint64_t len) {
        if (at > bytes.size() || len > bytes.size() - at) return 0;
        memcpy(bytes.data() + at, data, len);
        return len;
    }
};

static int openInput(const char *name, off_t min, off_t max, size_t &size) {
    int fd = open(name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < min || st.st_size > max) {
        close(fd);
        return -1;
    }
    size = size_t(st.st_size);
    return fd;
}

int main(int argc, char **argv) {
    if (argc != 4) {
        fprintf(stderr, "usage: check-retained-store seed.dbr header-and-bitmap retained-apfs.raw\n");
        return 2;
    }
    const auto prefixBytes = persist::pageBlock(diskPages, 0) * persist::kBlock;
    size_t packedSize, ignored;
    const int seedFd = openInput(argv[1], 32, 256 << 20, packedSize);
    Store store{openInput(argv[2], prefixBytes, prefixBytes, ignored),
                openInput(argv[3], diskBytes, diskBytes, ignored)};
    if (seedFd < 0 || store.prefix < 0 || store.image < 0) return 3;
    std::vector<uint8_t> packed(packedSize);
    if (pread(seedFd, packed.data(), packedSize, 0) != ssize_t(packedSize)) return 3;
    close(seedFd);
    uint64_t logical = 0, count = 0;
    if (!ramPackedLayout(packed.data(), packed.size(), &logical) || logical != diskBytes ||
        !seedCountNonzero(packed.data(), packed.size(), &count) || !count) return 4;
    std::vector<uint64_t> indices(count);
    std::vector<uint8_t *> pointers(count);
    struct Pages {
        std::vector<Page> storage;
        size_t next = 0;
        uint8_t *allocate() {
            return next < storage.size() ? storage[next++].data() : nullptr;
        }
    } allocator{std::vector<Page>(count)};
    SeedDisk seed;
    seed.bytes = logical;
    seed.capacity = count;
    seed.index = indices.data();
    seed.page = pointers.data();
    if (!seedImportSparse(seed, packed.data(), packed.size(), allocator)) return 4;
    uint8_t identity[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_CTX hash;
    seedIdentity(seed, hash, [](auto &h) { CC_SHA256_Init(&h); },
                 [](auto &h, const void *p, size_t n) { CC_SHA256_Update(&h, p, CC_LONG(n)); },
                 [](auto &h, uint8_t *v) { CC_SHA256_Final(v, &h); }, identity);
    // A foreign seed must be refused by the same read-only admission path as a cold reopen.
    persist::Overlay overlay;
    std::vector<uint8_t> bits(persist::bitmapBlocks(diskPages) * persist::kBlock);
    if (overlay.open(store, diskPages, identity, true, bits.data()) != persist::Open::Resumed) {
        fprintf(stderr, "RamBlock refused store header (status %d)\n", overlay.header);
        return 5;
    }
    std::array<uint8_t, 32 * persist::kBlock> stage;
    ReadBuffer buffer{std::vector<uint8_t>(1 << 20)};
    CC_SHA256_Init(&hash);
    for (uint64_t cursor = 0; cursor < diskBytes; cursor += buffer.bytes.size()) {
        bool failed = false;
        if (directDiskIO(seed, overlay, store, stage.data(), 32, false, cursor,
                         buffer.bytes.size(), buffer, &failed) != buffer.bytes.size() || failed) return 6;
        CC_SHA256_Update(&hash, buffer.bytes.data(), CC_LONG(buffer.bytes.size()));
    }
    uint8_t result[CC_SHA256_DIGEST_LENGTH];
    CC_SHA256_Final(result, &hash);
    for (auto byte : result) printf("%02x", byte);
    printf(" %llu\n", static_cast<unsigned long long>(overlay.present));
    return 0;
}
