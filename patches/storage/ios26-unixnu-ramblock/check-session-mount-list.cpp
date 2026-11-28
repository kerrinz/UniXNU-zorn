// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include "ZornSessionMountList26.inc"

int main()
{
    assert(!zorn_mount_list_begin("lsd", ZORN_MLIST_64, true));
    zorn_mount_list_finish(false, ZORN_MLIST_DATA_HFS, 0);
    assert(!zornMountListEvents);
    assert(zorn_mount_list_begin("usermanagerd", ZORN_MLIST_64, false));
    zorn_mount_list_finish(true, 0, 0);
    assert(zorn_mount_list_begin("usermanagerd", ZORN_MLIST_LEGACY, true));
    const auto data = zorn_mount_list_path("/private/var", "hfs");
    assert(data == ZORN_MLIST_DATA_HFS);
    assert(zorn_mount_list_path("/private/var/tmp", "hfs") == ZORN_MLIST_OTHER);
    assert(zorn_mount_list_path("/System/Volumes/Data", "apfs") == ZORN_MLIST_DATA_APFS);
    assert(zorn_mount_list_path("/var", "different") == ZORN_MLIST_DATA_OTHER);
    assert(zorn_mount_list_path("/dev", "devfs") == ZORN_MLIST_DEVFS);
    const auto root = zorn_mount_list_path("/", "hfs");
    std::thread mount1([&]{ zorn_mount_list_finish(true, data, 0); });
    std::thread mount2([&]{ zorn_mount_list_finish(true, root, 0); });
    mount1.join();
    mount2.join();
    const unsigned before = ZORN_MLIST_LEGACY | ZORN_MLIST_64 | ZORN_MLIST_COUNT |
        ZORN_MLIST_BUFFER | ZORN_MLIST_OK | ZORN_MLIST_DATA_HFS | ZORN_MLIST_ROOT;
    assert(zornMountListEvents == before);
    zorn_mount_list_empty_path();
    assert(zorn_mount_list_begin("usermanagerd", ZORN_MLIST_64, true));
    zorn_mount_list_finish(true, ZORN_MLIST_DATA_APFS, 14);
    const unsigned after = ZORN_MLIST_64 | ZORN_MLIST_BUFFER | ZORN_MLIST_ERROR;
    assert(zornMountListEvents == (ZORN_MLIST_EMPTY | (uint64_t(after) << 24) | before));
    zorn_mount_list_empty_path();
    char line[64];
    const auto n = zorn26_session_mount_list_line(line, sizeof(line), 21);
    assert(n == strlen(line) && !strcmp(line, "K80 SMNT26 21 800000002a0000df\r\n"));
    assert(!zorn26_session_mount_list_line(line, n, 21));
    assert(zorn26_session_mount_list_line(line, n + 1, 21) == n);
}
