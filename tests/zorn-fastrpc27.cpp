// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#define ZORN_RPC_HOST
#ifdef ZORN_PRIVATE_REGISTRY
#include "ZornSensorRegistry.h"
#else
#define ZORN_REG_VERSION "version=1"
struct SensorEntry { const char *name; uint32_t offset, size; int64_t mtime; };
constexpr SensorEntry kRegEntries[] = {{"test.group", 0, 3, 1}};
constexpr SensorEntry kExtraEntries[] = {{"test.meta", 3, 1, 1}};
constexpr uint32_t kRegCount = 1, kExtraCount = 1;
constexpr SensorEntry kConfigEntries[] = {{"a.json", 4, 3, 42}, {"json.lst", 7, 7, 42}};
constexpr uint32_t kConfigCount = 2;
constexpr uint8_t kRegBlob[] = {1, 2, 3, 4, '{', '}', '\n', 'a', '.', 'j', 's', 'o', 'n', '\n'};
#endif
#include "ZornSensorFastRpc.cpp"

int main()
{
    uint8_t path[512] = "/mnt/vendor/persist/sensors/registry/registry/";
    uint8_t mode[] = "rb", entry[264], info[96], data[4096];
    uint64_t dir = 0;
    uint32_t args[2]{}, reply[2]{};
    RevArg a[6]{};
    auto call = [&](unsigned mid, unsigned in, unsigned out) {
        return dispatchAppsStd(fastrpcScalars(mid, in, out), a);
    };
    a[1] = {path, uint32_t(strlen((char *)path)+1)};
    a[2] = {(uint8_t *)&dir, 8};
    assert(!call(26, 2, 1) && dir);
    for (unsigned i = 0; i <= kRegCount; ++i) {
        a[0] = {(uint8_t *)&dir, 8};
        a[1] = {entry, sizeof(entry)};
        assert(!call(28, 1, 1) && entry[260] == (i == kRegCount));
        if (i == kRegCount) break;
        const auto &file = kRegEntries[i];
        assert(!strcmp((char *)entry + 4, file.name));
        snprintf((char *)path, sizeof(path), "/persist/sensors/registry/registry/%s", file.name);
        args[0] = 31;
        a[0] = {(uint8_t *)args, 8};
        a[1] = {path, uint32_t(strlen((char *)path)+1)};
        a[2] = {info, sizeof(info)};
        assert(!call(31, 2, 1));
        uint64_t size;
        memcpy(&size, info + 40, 8);
        assert(size == file.size);
        a[2] = {mode, sizeof(mode)};
        a[3] = {(uint8_t *)args, 4};
        --a[1].len;
        assert(call(0, 3, 1) == kAeeEBadParm);
        ++a[1].len;
        assert(!call(0, 3, 1));
        args[1] = sizeof(data);
        a[1] = {(uint8_t *)reply, 8};
        a[2] = {data, sizeof(data)};
        unsigned pos = 0;
        do {
            assert(!call(4, 1, 2) && reply[0] <= size - pos);
            assert(!memcmp(data, kRegBlob + file.offset + pos, reply[0]));
            pos += reply[0];
        } while (!reply[1]);
        assert(pos == size && !call(3, 1, 0) && call(4, 1, 2) == kErrnoEbadf);
    }
    assert(!call(27, 1, 0) && call(28, 1, 1) == kErrnoEbadf);
    const char *roots[] = {"/odm/etc/sensors/config", "/vendor/etc/sensors/config"};
    for (auto root : roots) {
        snprintf((char *)path, sizeof(path), "%s", root);
        a[1] = {path, uint32_t(strlen((char *)path)+1)};
        a[2] = {(uint8_t *)&dir, 8};
        assert(!call(26, 2, 1));
        for (unsigned i = 0; i <= kConfigCount; ++i) {
            a[0] = {(uint8_t *)&dir, 8};
            a[1] = {entry, sizeof(entry)};
            assert(!call(28, 1, 1) && entry[260] == (i == kConfigCount));
            if (i == kConfigCount) break;
            const auto &file = kConfigEntries[i];
            assert(!strcmp((char *)entry + 4, file.name));
            snprintf((char *)path, sizeof(path), "%s/%s", root, file.name);
            args[0] = 31;
            a[0] = {(uint8_t *)args, 8};
            a[1] = {path, uint32_t(strlen((char *)path)+1)};
            a[2] = {info, sizeof(info)};
            assert(!call(31, 2, 1));
            int64_t stamp;
            memcpy(&stamp, info + 64, 8);
            assert(stamp == file.mtime);
            if (strcmp(file.name, "json.lst")) continue;
            a[3] = a[1];
            a[4] = {mode, sizeof(mode)};
            a[5] = {(uint8_t *)args, 4};
            assert(!call(19, 5, 1));
            args[1] = sizeof(data);
            a[1] = {(uint8_t *)reply, 4};
            a[2] = {data, sizeof(data)};
            unsigned pos = 0;
            for (unsigned line = 1; line < kConfigCount; ++line) {
                assert(!call(20, 1, 2) && !reply[0]);
                const auto n = strlen((char *)data);
                assert(n && data[n-1] == '\n' && pos + n <= file.size);
                assert(!memcmp(data, kRegBlob + file.offset + pos, n));
                pos += n;
            }
            assert(pos == file.size && !call(20, 1, 2) && reply[0]);
            assert(!call(3, 1, 0));
        }
        assert(!call(27, 1, 0));
    }
    printf("FastRPC registry round trip passed for %u entries\n", kRegCount);
}
