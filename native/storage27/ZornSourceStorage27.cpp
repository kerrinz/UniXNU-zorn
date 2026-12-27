// SPDX-License-Identifier: BSD-2-Clause-Patent
// Start the K80 SM8650 source-built UFS + RamBlock storage runtime after
// original IOStorageFamily and APFS load on arm64e iOS 27 (24A446).
#include <IOKit/IOService.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <IOKit/IOLib.h>
#include <IOKit/storage/IOBlockStorageDevice.h>
#include <libkern/OSKextLib.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>

extern kmod_info_t g_kernel_kmod_info;
extern "C" void zorn_storage27_base_init(void) __asm__("__GLOBAL__sub_I_IOBlockStorageDevice.cpp");
extern "C" void zorn_storage27_ufs_init(void) __asm__("__GLOBAL__sub_I_ZornUfs27.cpp");
extern "C" void zorn_storage27_ram_init(void) __asm__("__GLOBAL__sub_I_NativeRamBlock.cpp");
extern "C" bool zorn_source_root_policies_load(void);
extern "C" bool zorn_ufs27_start(IOService *provider);
extern "C" void zorn_gpu27_start(void) __attribute__((weak));

static const OSMetaClass *gStorageParent;
static bool gAttempted;

extern "C" const OSMetaClass *native_source_storage_parent(void)
{
    if (!gStorageParent) {
        panic("ZornSourceStorage27: metaclass initialized before IOStorageFamily");
    }
    return gStorageParent;
}

static void zorn_pmgr27_publish(IOService *provider)
{
    unsigned mode = 0;
    if (!PE_parse_boot_argn("pmgr", &mode, sizeof(mode)) || mode != 2) {
        return;
    }
    OSReturn status = OSKextLoadKextWithIdentifier("com.apple.driver.ApplePMGR");
    if (status != kOSReturnSuccess) {
        printf("[ZORN27] pmgr: ApplePMGR load failed 0x%x\n", status);
        return;
    }
    const OSSymbol *sym = OSSymbol::withCString("ApplePMGRNub");
    const OSMetaClass *meta = sym ? OSMetaClass::getMetaClassWithName(sym) : nullptr;
    OSSafeReleaseNULL(sym);
    if (!meta) {
        printf("[ZORN27] pmgr: ApplePMGRNub metaclass missing\n");
        return;
    }
    IOService *nub = OSDynamicCast(IOService, meta->alloc());
    if (!nub || !nub->init()) {
        printf("[ZORN27] pmgr: ApplePMGRNub alloc/init failed\n");
        OSSafeReleaseNULL(nub);
        return;
    }
    if (!nub->attach(provider)) {
        printf("[ZORN27] pmgr: ApplePMGRNub attach failed\n");
        OSSafeReleaseNULL(nub);
        return;
    }
    const bool started = nub->start(provider);
    nub->registerService(kIOServiceSynchronous);
    OSDictionary *m = IOService::serviceMatching("ApplePMGRNub");
    IOService *matched = m ? IOService::waitForMatchingService(m, 1000000ULL) : nullptr;
    OSSafeReleaseNULL(m);
    printf("[ZORN27] pmgr: ApplePMGRNub=%p started=%d matched=%d\n",
           nub, started ? 1 : 0, matched == nub ? 1 : 0);
    OSSafeReleaseNULL(matched);
}

static void start_data_disk(IOService *provider)
{
    IORegistryEntry *map = IORegistryEntry::fromPath("/chosen/memory-map", gIODTPlane);
    const bool hasSeed = map && (map->getProperty("PackedRAMDisk") || map->getProperty("RAMDisk"));
    OSSafeReleaseNULL(map);
    if (!hasSeed) {
        printf("[ZORN27] storage: no RAMDisk/PackedRAMDisk in /chosen/memory-map\n");
        return;
    }
    IOService *disk = OSDynamicCast(IOService, OSMetaClass::allocClassWithName("NativeRamBlock"));
    if (!disk) {
        panic("ZornSourceStorage27: cannot allocate NativeRamBlock");
    }
    const char *step = !disk->init() ? "init" :
                       !disk->attach(provider) ? "attach" :
                       !disk->start(provider) ? "start" : nullptr;
    if (step) {
        panic("ZornSourceStorage27: NativeRamBlock %s failed", step);
    }
    printf("[ZORN27] storage: NativeRamBlock Data disk started\n");
}

extern "C" void native_source_storage_start(void)
{
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("native-source-storage", &enabled, sizeof(enabled)) || enabled != 1 || gAttempted) {
        return;
    }
    gAttempted = true;
    printf("[ZORN27] storage: loading IOStorageFamily\n");

    OSReturn status = OSKextLoadKextWithIdentifier("com.apple.iokit.IOStorageFamily");
    if (status != kOSReturnSuccess) {
        panic("ZornSourceStorage27: IOStorageFamily load failed 0x%x", status);
    }
    const OSSymbol *name = OSSymbol::withCString("IOBlockStorageDevice");
    gStorageParent = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
    if (name) {
        name->release();
    }
    if (!gStorageParent || gStorageParent->getClassSize() != sizeof(IOBlockStorageDevice)) {
        panic("ZornSourceStorage27: IOBlockStorageDevice size mismatch orig=%u src=%lu",
              gStorageParent ? gStorageParent->getClassSize() : 0, sizeof(IOBlockStorageDevice));
    }

    printf("[ZORN27] storage: authenticating RootPolicies\n");
    if (!zorn_source_root_policies_load()) {
        panic("ZornSourceStorage27: RootPolicies handoff or authentication failed");
    }

    printf("[ZORN27] storage: loading APFS\n");
    status = OSKextLoadKextWithIdentifier("com.apple.filesystems.apfs");
    if (status != kOSReturnSuccess) {
        panic("ZornSourceStorage27: APFS load failed 0x%x", status);
    }

    void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if (!handle) {
        panic("ZornSourceStorage27: preModLoad failed");
    }
    zorn_storage27_base_init();
    zorn_storage27_ufs_init();
    zorn_storage27_ram_init();
    status = OSMetaClass::postModLoad(handle);
    if (status != kOSReturnSuccess) {
        panic("ZornSourceStorage27: postModLoad failed 0x%x", status);
    }

    OSDictionary *matching = IOService::serviceMatching("IOPlatformExpertDevice");
    IOService *provider = matching ? IOService::waitForMatchingService(matching, 5000000000ULL) : nullptr;
    if (matching) {
        matching->release();
    }
    if (!provider) {
        panic("ZornSourceStorage27: IOPlatformExpertDevice unavailable");
    }

    zorn_pmgr27_publish(provider);
    printf("[ZORN27] storage: starting ZornUfs27\n");
    if (!zorn_ufs27_start(provider)) {
        panic("ZornSourceStorage27: ZornUfs27 start failed");
    }
    printf("[ZORN27] storage: ZornUfs27 ready\n");

    start_data_disk(provider);
    if (zorn_gpu27_start) {
        zorn_gpu27_start();
    }
}

// Safe weak defaults for optional NativeRamBlock persistence / loader-free hooks
// (static kernel links cannot leave weak_import symbols unresolved).
struct NativeUfsStoreRun { uint64_t rel; uint32_t blocks; void *dst; };
extern "C" {
__attribute__((weak, visibility("hidden"))) bool ml_static_mfree_prepare(vm_offset_t, vm_size_t) { return false; }
__attribute__((weak, visibility("hidden"))) unsigned native_ufs_store_mode(void) { return 0; }
__attribute__((weak, visibility("hidden"))) int native_ufs_store_open(uint64_t, uint64_t *, const char **) { return 0; }
__attribute__((weak, visibility("hidden"))) int native_ufs_store_read(uint64_t, uint32_t, void *) { return 0; }
__attribute__((weak, visibility("hidden"))) int native_ufs_store_readv(const NativeUfsStoreRun *, uint32_t) { return 0; }
__attribute__((weak, visibility("hidden"))) int native_ufs_store_write(uint64_t, uint32_t, const void *) { return 0; }
__attribute__((weak, visibility("hidden"))) int native_ufs_store_write_cached(uint64_t, uint32_t, const void *) { return 0; }
__attribute__((weak, visibility("hidden"))) int native_ufs_store_sync(void) { return 0; }
__attribute__((weak, visibility("hidden"))) unsigned native_ufs_store_gpt_check(void) { return 0; }
}
