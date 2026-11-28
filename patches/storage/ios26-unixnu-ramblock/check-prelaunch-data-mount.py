#!/usr/bin/env python3
"""Exercise the pre-launch filesystem check with the board's APFS selection code."""
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
media = (HERE / 'ZornPersistentDataMedia26.inc').read_text()
selection = media[media.index('static int\nzorn26_selected_apfs_device'):
                  media.index('static int\nzorn26_apfs_data_device SYSCTL_HANDLER_ARGS')]
fixture = r'''
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <sys/types.h>
struct Device { dev_t id; unsigned refs; };
using vnode_t = Device *;
struct Mount { const char *f_mntonname, *f_fstypename; bool ro; vnode_t device; };
using mount_t = Mount *;
static mount_t vfs_statfs(mount_t mp) { return mp; }
static bool vfs_isrdonly(mount_t mp) { return mp->ro; }
#ifdef ZORN_RETAINED_APFS_DATA
static constexpr dev_t NODEV = -1;
static vnode_t vfs_devvp(mount_t mp) {
    if (mp->device) ++mp->device->refs;
    return mp->device;
}
static dev_t vnode_specrdev(vnode_t v) { return v->id; }
static void vnode_put(vnode_t v) { assert(v->refs == 1); --v->refs; }
static int storeMode = 2, native_ram_block_ready = 1, native_data_persist_state = 2;
static int native_ufs_store_mode() { return storeMode; }
static const char zornApfsVolumeUUID[] = "selected-volume";
static const uint8_t zornApfsSeedIdentity[32] = {42};
static bool found = true;
static uint8_t digest = 42;
static dev_t selected = 19;
static uint64_t mediaBytes = UINT64_C(4) << 30;
static int native_ram_block_volume_seed(const char *uuid, dev_t *dev, char *path, size_t size,
                                        uint64_t *base, uint64_t *bytes, uint8_t hash[32]) {
    assert(strcmp(uuid, zornApfsVolumeUUID) == 0 && size >= sizeof("/dev/disk1s1"));
    strcpy(path, "/dev/disk1s1");
    *dev = selected;
    *base = 0;
    *bytes = mediaBytes;
    hash[0] = digest;
    return found;
}
'''
checks = r'''
#endif
#include "ZornWritableDataMount26.h"
int main() {
    Device device = {19, 0};
    Mount volume = {"/private/var", "apfs", false, &device};
#ifdef ZORN_RETAINED_APFS_DATA
    assert(zorn26_writable_data_mount(&volume) && device.refs == 0);
    device.id++; assert(!zorn26_writable_data_mount(&volume) && device.refs == 0); device.id--;
    volume.device = nullptr; assert(!zorn26_writable_data_mount(&volume)); volume.device = &device;
    digest++; assert(!zorn26_writable_data_mount(&volume)); digest--;
    mediaBytes--; assert(!zorn26_writable_data_mount(&volume)); mediaBytes++;
    selected = NODEV; assert(!zorn26_writable_data_mount(&volume)); selected = 19;
    found = false; assert(!zorn26_writable_data_mount(&volume)); found = true;
    native_data_persist_state = 0; assert(!zorn26_writable_data_mount(&volume)); native_data_persist_state = 2;
    native_ram_block_ready = 0; assert(!zorn26_writable_data_mount(&volume)); native_ram_block_ready = 1;
    storeMode = 1; assert(!zorn26_writable_data_mount(&volume)); storeMode = 2;
    volume.f_fstypename = "hfs"; assert(!zorn26_writable_data_mount(&volume));
    volume.f_fstypename = "apfs";
#else
    assert(!zorn26_writable_data_mount(&volume));
    volume.f_fstypename = "hfs";
#endif
    assert(zorn26_writable_data_mount(&volume));
    volume.ro = true; assert(!zorn26_writable_data_mount(&volume)); volume.ro = false;
    volume.f_mntonname = "/"; assert(!zorn26_writable_data_mount(&volume));
    assert(device.refs == 0);
}
'''
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / 'check.cpp'
    source.write_text(fixture + selection + checks)
    for flags in ([], ['-DZORN_RETAINED_APFS_DATA=1']):
        exe = Path(temp) / 'check'
        subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined',
                        '-iquote', str(HERE), *flags, str(source), '-o', str(exe)], check=True)
        subprocess.run([exe], check=True)
print('PASS pre-launch Data mount selection in HFSX and APFS builds')
