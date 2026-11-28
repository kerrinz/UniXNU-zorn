// SPDX-License-Identifier: BSD-2-Clause-Patent
// The bit order follows the sorted System/Library/DataClassMigrators in 23G90.
// Each CFBundleExecutable was read from its Info.plist.
#pragma once

namespace ZornMigrationCatalog26 {
constexpr const char *plugins[] = {
    "00LaunchServicesMigrator",
    "AMFIMigrator",
    "AccessibilityDataMigration",
    "Accounts",
    "AccountsObsolescence",
    "AddressBookLegacy",
    "AirTrafficMigrator",
    "AnisetteMigrator",
    "AppUserDataMigrator",
    "AppleAccountMigrator",
    "BuddyMigrator",
    "CallHistoryDataMigrator",
    "CloudRecentsMigrator",
    "CloudTabsMigrator",
    "ContainerMigrator",
    "CookieDataMigrator",
    "CoreLocationMigrator",
    "CoreTimeMigrator",
    "DAAccount",
    "FaceTimeMigrator",
    "FitnessMigrator",
    "HAENDataMigrator",
    "InternationalSupportMigrator",
    "KeyboardMigrator",
    "KeyboardUIMigrator",
    "KeychainMigrator",
    "LanguageAssetMigrator",
    "LegacyMessageAccountsMigrator",
    "MCCleanup",
    "MCMDM",
    "MCProfile",
    "MKBMigrator",
    "MSUDataMigrator",
    "MediaLibrary",
    "MergeBuddyProvisioningResponse",
    "MessageAccountsMigrator",
    "MessagesDataMigrator",
    "MobileActivationMigrator",
    "MobileAsset",
    "MobileGestaltMigrator",
    "MobileMailMigrator",
    "MobileSafari",
    "MobileSlideShow",
    "PassbookDataMigrator",
    "PreferencesMigrator",
    "RestorePostProcess",
    "Shortcuts",
    "Siri",
    "SpringBoard",
    "StocksMigrator",
    "SystemAppMigrator",
    "TVMigrator",
    "Tones",
    "Vibrations",
    "WebBookmarks",
    "WiFiDataMigrator",
    "iTunesStore",
};
static_assert(sizeof(plugins) / sizeof(plugins[0]) <= 64);

struct Observations {
    uint64_t manifests, executables, nativeManifests, nativeExecutables;
    unsigned services, pages, ioErrors, capacityErrors;
};

enum Event : unsigned { Migrator = 1, Wrapper = 2, Helper = 4, Directory = 8, NativeDirectory = 16 };

inline void recordExec(Observations &state, const char *path)
{
    constexpr char prefix[] = "/System/Library/PrivateFrameworks/DataMigration.framework/XPCServices/";
    if (!path || strncmp(path, prefix, sizeof(prefix) - 1)) return;
    const char *leaf = path + sizeof(prefix) - 1;
    unsigned flag = 0;
    if (!strcmp(leaf, "com.apple.datamigrator.xpc/com.apple.datamigrator")) flag = Migrator;
    else if (!strcmp(leaf, "com.apple.migrationpluginwrapper.xpc/com.apple.migrationpluginwrapper")) flag = Wrapper;
    else if (!strcmp(leaf, "datamigratorhelper.xpc/datamigratorhelper")) flag = Helper;
    if (flag) __atomic_fetch_or(&state.services, flag, __ATOMIC_RELAXED);
}

template<class NativeActor>
inline void recordOpen(Observations &state, const char *path, NativeActor isNative)
{
    constexpr char catalog[] = "/System/Library/DataClassMigrators";
    constexpr char cryptex[] = "/System/Cryptexes/App";
    if (!path) return;
    if (!strncmp(path, cryptex, sizeof(cryptex) - 1)) path += sizeof(cryptex) - 1;
    if (strncmp(path, catalog, sizeof(catalog) - 1)) return;
    const char *bundle = path + sizeof(catalog) - 1;
    if (!*bundle || !strcmp(bundle, "/")) {
        const unsigned flags = isNative() ? Directory | NativeDirectory : Directory;
        __atomic_fetch_or(&state.services, flags, __ATOMIC_RELAXED);
        return;
    }
    if (*bundle++ != '/') return;
    const char *slash = strchr(bundle, '/');
    constexpr char suffix[] = ".migrator";
    if (!slash || size_t(slash - bundle) <= sizeof(suffix) - 1 ||
        memcmp(slash - (sizeof(suffix) - 1), suffix, sizeof(suffix) - 1)) return;
    const size_t length = size_t(slash - bundle) - (sizeof(suffix) - 1);
    const char *file = slash + 1;
    const bool manifest = !strcmp(file, "Info.plist");
    if (!manifest && (strlen(file) != length || memcmp(file, bundle, length))) return;
    for (unsigned i = 0; i < sizeof(plugins) / sizeof(plugins[0]); ++i) {
        if (strlen(plugins[i]) != length || memcmp(plugins[i], bundle, length)) continue;
        const uint64_t bit = UINT64_C(1) << i;
        __atomic_fetch_or(manifest ? &state.manifests : &state.executables, bit, __ATOMIC_RELAXED);
        if (isNative())
            __atomic_fetch_or(manifest ? &state.nativeManifests : &state.nativeExecutables, bit, __ATOMIC_RELEASE);
        return;
    }
}

// The serialized media queue is the sole writer. Pages are held until the device closes.
inline void recordIO(Observations &state, uint64_t resident, bool failed, bool limit)
{
    __atomic_store_n(&state.pages, unsigned(resident / 4096), __ATOMIC_RELAXED);
    if (failed) __atomic_fetch_add(&state.ioErrors, 1u, __ATOMIC_RELAXED);
    if (limit) __atomic_fetch_add(&state.capacityErrors, 1u, __ATOMIC_RELEASE);
}

inline unsigned format(const Observations &state, char *line, unsigned capacity, unsigned transfer)
{
    // Read subset masks first. A concurrently reported native open must appear in its total mask.
    const auto nativeInfo = __atomic_load_n(&state.nativeManifests, __ATOMIC_ACQUIRE);
    const auto nativeExec = __atomic_load_n(&state.nativeExecutables, __ATOMIC_ACQUIRE);
    const auto limit = __atomic_load_n(&state.capacityErrors, __ATOMIC_ACQUIRE);
    const int bytes = snprintf(line, capacity, "K80 MCAT26 %u %02x %016llx %016llx %016llx %016llx %u %u %u\r\n",
        transfer, __atomic_load_n(&state.services, __ATOMIC_RELAXED),
        (unsigned long long)__atomic_load_n(&state.manifests, __ATOMIC_RELAXED),
        (unsigned long long)__atomic_load_n(&state.executables, __ATOMIC_RELAXED),
        (unsigned long long)nativeInfo, (unsigned long long)nativeExec,
        __atomic_load_n(&state.pages, __ATOMIC_RELAXED),
        __atomic_load_n(&state.ioErrors, __ATOMIC_RELAXED), limit);
    return bytes > 0 && unsigned(bytes) < capacity ? unsigned(bytes) : 0;
}
}
