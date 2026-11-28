// Included after the official NativeRamBlock class.
#ifdef ZORN_RETAINED_APFS_DATA
#include <sys/mount.h>
#include <sys/vnode.h>

static int
zorn26_selected_apfs_device(dev_t &device, char *path, size_t path_size)
{
    if (native_ufs_store_mode() != 2 ||
        !__atomic_load_n(&native_ram_block_ready, __ATOMIC_ACQUIRE))
        return ENOENT;
    uint64_t base = 0, bytes = 0;
    uint8_t identity[32] = {};
    if (!native_ram_block_volume_seed(zornApfsVolumeUUID, &device, path, path_size,
                                      &base, &bytes, identity) || device == NODEV ||
        bytes != (UINT64_C(4) << 30) || memcmp(identity, zornApfsSeedIdentity, sizeof(identity)))
        return ENOENT;
    if (native_data_persist_state != 2)
        return EIO;
    return 0;
}

// Match the mounted device to the IOMedia selected for this boot's UUID and seed.
static bool
zorn26_apfs_device_matches(mount_t mount, dev_t selected)
{
    vnode_t device = vfs_devvp(mount);
    if (!device)
        return false;
    const bool matches = vnode_specrdev(device) == selected;
    vnode_put(device);
    return matches;
}

extern "C" int
zorn26_selected_apfs_mount(mount_t mount)
{
    char path[64] = {};
    dev_t device = NODEV;
    return !zorn26_selected_apfs_device(device, path, sizeof(path)) &&
        zorn26_apfs_device_matches(mount, device);
}

static int
zorn26_apfs_data_device SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    char path[64] = {};
    dev_t device = NODEV;
    int error = zorn26_selected_apfs_device(device, path, sizeof(path));
    if (error)
        return error;
    if (arg2) {
        vnode_t root = nullptr;
        error = vnode_lookup("/private/var", 0, &root, vfs_context_current());
        if (error)
            return error;
        mount_t mount = vnode_mount(root);
        if (!vnode_isvroot(root) || (vfs_flags(mount) & MNT_RDONLY) ||
            strcmp(vfs_statfs(mount)->f_fstypename, "apfs") ||
            !zorn26_apfs_device_matches(mount, device))
            error = EINVAL;
        vnode_put(root);
        if (error)
            return error;
    }
    return SYSCTL_OUT(req, path, strlen(path) + 1);
}

SYSCTL_PROC(_kern, OID_AUTO, zorn26_apfs_data_device, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED,
    nullptr, 0, zorn26_apfs_data_device, "A", "K80 retained APFS volume selected by UUID and seed");
SYSCTL_PROC(_kern, OID_AUTO, zorn26_apfs_data_mounted, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED,
    nullptr, 1, zorn26_apfs_data_device, "A", "K80 verified writable APFS mount on /private/var");
#else
static int
zorn26_data_device SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
#ifdef ZORN_ISOLATED_MIGRATION_DATA
    if (!zorn26_isolated_data_selected() ||
#else
    if (native_ufs_store_mode() != 2 ||
#endif
        !__atomic_load_n(&native_ram_block_ready, __ATOMIC_ACQUIRE))
        return ENOENT;

    auto *matching = IOService::serviceMatching("IOMedia");
    if (!matching)
        return ENOMEM;
    auto *mediaList = IOService::getMatchingServices(matching);
    matching->release();
    if (!mediaList)
        return ENOENT;

    char path[32] = {};
    unsigned matches = 0;
    while (auto *object = mediaList->getNextObject()) {
        auto *media = OSDynamicCast(IOMedia, object);
        if (!media || !media->isWhole() || !media->isWritable() ||
            media->getSize() != (UINT64_C(4) << 30))
            continue;
        auto *driver = media->getProvider();
        auto *ram = driver ? OSDynamicCast(NativeRamBlock, driver->getProvider()) : nullptr;
        if (!ram)
            continue;
        ++matches;
        auto *name = OSDynamicCast(OSString, media->getProperty(kIOBSDNameKey));
        if (!name || name->getLength() < 5 || name->getLength() > 14)
            continue;
        const char *bsd = name->getCStringNoCopy();
        if (strncmp(bsd, "disk", 4))
            continue;
        size_t index = 4;
        while (bsd[index] >= '0' && bsd[index] <= '9')
            ++index;
        if (index != name->getLength())
            continue;
        snprintf(path, sizeof(path), "/dev/%s", bsd);
    }
    mediaList->release();
    if (matches != 1 || !path[0])
        return ENOENT;
#ifdef ZORN_ISOLATED_MIGRATION_DATA
    zorn26_isolated_data_advance(ZornIsolatedDataStage::BSDDeviceResolved);
#endif
    return SYSCTL_OUT(req, path, strlen(path) + 1);
}

SYSCTL_PROC(_kern, OID_AUTO, zorn26_data_device, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED,
    nullptr, 0, zorn26_data_device, "A", "K80 iOS 26 persistent Data block device");
#endif

#if defined(ZORN_PERSISTENT_START_DELAY_MS) || defined(ZORN_PERSISTENT_START_GPU_READY_MS)
static unsigned persistentStartDelayState;
#endif

#ifdef ZORN_PERSISTENT_START_DELAY_MS
extern "C" unsigned zorn26_persistent_start_delay_observed()
{
    return __atomic_load_n(&persistentStartDelayState, __ATOMIC_ACQUIRE) == 2 ?
        ZORN_PERSISTENT_START_DELAY_MS : 0;
}
#endif

#ifdef ZORN_PERSISTENT_START_GPU_READY_MS
extern "C" bool zorn26_wait_persistent_start_gpu(unsigned timeoutMs);

extern "C" unsigned zorn26_persistent_start_gpu_observed()
{
    const auto state = __atomic_load_n(&persistentStartDelayState, __ATOMIC_ACQUIRE);
    return state < 2 ? 0 : state - 1;
}
#endif

static int
zorn26_data_mode SYSCTL_HANDLER_ARGS
{
    (void)oidp;
    (void)arg1;
    (void)arg2;
    unsigned requested = 0;
#ifdef ZORN_ISOLATED_MIGRATION_DATA
    if (!zorn26_isolated_data_selected())
        return EINVAL;
    const int mode = 3;
#else
    const int mode = native_ufs_store_mode();
    if (PE_parse_boot_argn("zorn26_data_write", &requested, sizeof(requested)) &&
        requested == 1 && mode != 2)
        return EINVAL;
#if defined(ZORN_PERSISTENT_START_DELAY_MS) || defined(ZORN_PERSISTENT_START_GPU_READY_MS)
    unsigned expected = 0;
    if (mode == 2 && req->p && proc_pid(req->p) == 1 &&
        __atomic_compare_exchange_n(&persistentStartDelayState, &expected, 1, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
#ifdef ZORN_PERSISTENT_START_GPU_READY_MS
        const bool ready = zorn26_wait_persistent_start_gpu(ZORN_PERSISTENT_START_GPU_READY_MS);
#else
        IOSleep(ZORN_PERSISTENT_START_DELAY_MS);
        const bool ready = true;
#endif
        __atomic_store_n(&persistentStartDelayState, ready ? 2u : 3u, __ATOMIC_RELEASE);
    }
#endif
#endif
#ifdef ZORN_RETAINED_APFS_DATA
    if (mode != 2)
        return EINVAL;
    const int apfs_mode = 4;
    return SYSCTL_OUT(req, &apfs_mode, sizeof(apfs_mode));
#else
    return SYSCTL_OUT(req, &mode, sizeof(mode));
#endif
}

SYSCTL_PROC(_kern, OID_AUTO, zorn26_data_mode, CTLTYPE_INT | CTLFLAG_RD | CTLFLAG_LOCKED,
    nullptr, 0, zorn26_data_mode, "I", "K80 iOS 26 Data selection");
