// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornPlatformUuidInput26.h"

static bool zornPlatformUuidPublished;

extern "C" bool zorn26_platform_uuid_published()
{
    return __atomic_load_n(&zornPlatformUuidPublished, __ATOMIC_ACQUIRE);
}

// Called by the isolated Data owner at BSD init, before the first user process.
// IOBSDGetPlatformUUID waits for IOResources, then reads the provider property.
extern "C" void zorn26_publish_platform_uuid()
{
    auto *platform = IOService::getPlatform();
    auto *provider = platform ? platform->getProvider() : nullptr;
    auto *resources = IOService::getResourceService();
    if (!provider || !resources || provider->getProperty(kIOPlatformUUIDKey) ||
        resources->getProperty(kIOPlatformUUIDKey))
        return;

    auto *uuid = OSString::withCString(zornPlatformUuid);
    if (!uuid)
        return;
    if (provider->setProperty(kIOPlatformUUIDKey, uuid)) {
        IOService::publishResource(kIOPlatformUUIDKey, uuid);
        const bool published = resources->getProperty(kIOPlatformUUIDKey) == uuid;
        __atomic_store_n(&zornPlatformUuidPublished, published, __ATOMIC_RELEASE);
    }
    uuid->release();
}
