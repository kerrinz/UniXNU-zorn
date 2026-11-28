/* Host regression for the freestanding mount path. No mount or device I/O. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

enum scenario {
    valid, no_volume, wrong_device_type, mount_error, proof_error, proof_mismatch,
    stat_error, readonly_volume, wrong_fstype, wrong_mountpoint, wrong_source
};
static enum scenario scenario;
static const char device_path[] = "/dev/disk3s1";
static int mount_calls, sleeps;

static int
test_sysctl(const char *name, void *out, size_t *size, void *new_value, size_t new_size)
{
    assert(!new_value && !new_size && *size >= sizeof(device_path));
    int mounted = strcmp(name, "kern.zorn26_apfs_data_mounted") == 0;
    assert(mounted || strcmp(name, "kern.zorn26_apfs_data_device") == 0);
    if (scenario == no_volume || (mounted && scenario == proof_error))
        return -1;
    memcpy(out, device_path, sizeof(device_path));
    *size = sizeof(device_path);
    if (mounted && scenario == proof_mismatch)
        ((char *)out)[*size - 2] = '2';
    return 0;
}

static int
test_lstat(const char *path, struct stat *st)
{
    assert(strcmp(path, device_path) == 0);
    st->st_mode = scenario == wrong_device_type ? S_IFREG : S_IFBLK;
    return 0;
}

static int
test_mount(const char *type, const char *path, int flags, void *args)
{
    ++mount_calls;
    assert(!strcmp(type, "apfs") && !strcmp(path, "/private/var") && !flags);
    unsigned char expected[0x150] = {0};
    const char *spec = NULL;
    memcpy(&spec, args, sizeof(spec));
    assert(spec && !strcmp(spec, device_path));
    memcpy(expected, &spec, sizeof(spec));
    expected[16] = 1;
    expected[0x144] = expected[0x148] = 99;
    assert(!memcmp(args, expected, sizeof(expected)));
    if (scenario == mount_error) {
        errno = EIO;
        return -1;
    }
    return 0;
}

static int test_sleep(unsigned usec) { assert(usec == 50000); ++sleeps; return 0; }
static long test_syscall(long, long, long, long, long, long, long);
#define ZORN_RETAINED_APFS_DATA 1
#define lstat test_lstat
#define mount test_mount
#define sysctlbyname test_sysctl
#define usleep test_sleep
#define mini_syscall test_syscall
#include "../ios26-unixnu-ramblock/ZornPersistentDataInit26.inc"

static long
test_syscall(long number, long path, long buffer, long c, long d, long e, long f)
{
    assert(number == 345 && !strcmp((const char *)path, "/private/var"));
    assert(!c && !d && !e && !f);
    struct zorn_statfs64 *fs = (void *)buffer;
    memset(fs, 0, sizeof(*fs));
    fs->flags = scenario == readonly_volume ? MNT_RDONLY : 0;
    strcpy(fs->type_name, scenario == wrong_fstype ? "hfs" : "apfs");
    strcpy(fs->mounted_on, scenario == wrong_mountpoint ? "/" : "/private/var");
    strcpy(fs->mounted_from, scenario == wrong_source ? "/dev/disk3" : device_path);
    return scenario == stat_error ? -1 : 0;
}

int main(void)
{
    for (scenario = valid; scenario <= wrong_source; ++scenario) {
        mount_calls = sleeps = 0;
        assert(mount_persistent_data() == (scenario == valid));
        int unavailable = scenario == no_volume || scenario == wrong_device_type;
        assert(mount_calls == !unavailable);
        assert(sleeps == (unavailable ? 240 : 0));
    }
    puts("PASS retained APFS PID 1 mount ABI, bounded wait and post-mount checks");
    return 0;
}
