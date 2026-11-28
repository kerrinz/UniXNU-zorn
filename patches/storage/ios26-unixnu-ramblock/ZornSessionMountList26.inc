/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Successful getfsstat copyouts from usermanagerd, around its first empty-path statfs64 lookup. */
enum {
    ZORN_MLIST_LEGACY = 1, ZORN_MLIST_64 = 2,
    ZORN_MLIST_COUNT = 4, ZORN_MLIST_BUFFER = 8, ZORN_MLIST_OK = 16, ZORN_MLIST_ERROR = 32,
    ZORN_MLIST_ROOT = 64, ZORN_MLIST_DATA_HFS = 128, ZORN_MLIST_DATA_APFS = 256,
    ZORN_MLIST_DATA_OTHER = 512, ZORN_MLIST_DEVFS = 1024, ZORN_MLIST_OTHER = 2048
};
#define ZORN_MLIST_EMPTY (UINT64_C(1) << 63)
static uint64_t zornMountListEvents;

static void
zorn_mount_list_event(unsigned bits)
{
    uint64_t old = __atomic_load_n(&zornMountListEvents, __ATOMIC_RELAXED);
    uint64_t next;
    do {
        next = old | ((uint64_t)bits << ((old & ZORN_MLIST_EMPTY) ? 24 : 0));
    } while (next != old && !__atomic_compare_exchange_n(&zornMountListEvents, &old,
        next, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
}

static void
zorn_mount_list_empty_path(void)
{
    __atomic_fetch_or(&zornMountListEvents, ZORN_MLIST_EMPTY, __ATOMIC_RELAXED);
}

static bool
zorn_mount_list_begin(const char *process, unsigned abi, bool buffered)
{
    if (strcmp(process, "usermanagerd") != 0) return false;
    zorn_mount_list_event(abi | (buffered ? ZORN_MLIST_BUFFER : ZORN_MLIST_COUNT));
    return true;
}

static unsigned
zorn_mount_list_path(const char *mount, const char *type)
{
    if (!strcmp(mount, "/")) return ZORN_MLIST_ROOT;
    if (!strcmp(mount, "/private/var") || !strcmp(mount, "/var") ||
        !strcmp(mount, "/System/Volumes/Data")) {
        if (!strcmp(type, "hfs")) return ZORN_MLIST_DATA_HFS;
        if (!strcmp(type, "apfs")) return ZORN_MLIST_DATA_APFS;
        return ZORN_MLIST_DATA_OTHER;
    }
    if (!strcmp(mount, "/dev") && !strcmp(type, "devfs")) return ZORN_MLIST_DEVFS;
    return ZORN_MLIST_OTHER;
}

static void
zorn_mount_list_finish(bool selected, unsigned paths, int error)
{
    if (selected) zorn_mount_list_event(error ? ZORN_MLIST_ERROR : (paths | ZORN_MLIST_OK));
}

unsigned
zorn26_session_mount_list_line(char *line, unsigned capacity, unsigned transfer)
{
    const unsigned long long events = __atomic_load_n(&zornMountListEvents, __ATOMIC_RELAXED);
    const int length = snprintf(line, capacity, "K80 SMNT26 %u %016llx\r\n", transfer, events);
    return length > 0 && (unsigned)length < capacity ? (unsigned)length : 0;
}
