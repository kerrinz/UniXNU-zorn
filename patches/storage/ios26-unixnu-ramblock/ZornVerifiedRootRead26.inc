/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "ZornVerifiedRootRead26.h"
#include "ZornVerifiedRootTable26.h"
#if defined(ZORN26_SIGNED_ROOT_POLICY)
#include "ZornVerifiedRootSignedPolicy26.h"

namespace {
struct alignas(16) RootPolicyAllocation {
    size_t bytes;
};
}

extern "C" void *zornVrCalloc26(size_t count, size_t size)
{
    constexpr size_t limit = 64 * 1024 - sizeof(RootPolicyAllocation);
    if (!count || !size || count > limit / size) {
        return nullptr;
    }
    const size_t bytes = sizeof(RootPolicyAllocation) + count * size;
    auto *allocation = static_cast<RootPolicyAllocation *>(IOMallocZeroData(bytes));
    if (!allocation) {
        return nullptr;
    }
    allocation->bytes = bytes;
    return allocation + 1;
}

extern "C" void zornVrFree26(void *address)
{
    if (address) {
        auto *allocation = static_cast<RootPolicyAllocation *>(address) - 1;
        IOFreeData(allocation, allocation->bytes);
    }
}
#endif
extern "C" {
#include <corecrypto/ccdigest.h>
#include <corecrypto/ccsha2.h>
}
#if defined(ZORN26_SIGNED_NATIVE_ROOT)
#include <sys/mount.h>
#include <sys/vnode.h>

namespace {
ZornHfsRoot26 *signedRootOwner;
}

extern "C" bool zorn26SignedNativeRootMatches(vnode_t root, dev_t selected)
{
    auto *owner = __atomic_load_n(&signedRootOwner, __ATOMIC_ACQUIRE);
    if (!owner || !root || selected == NODEV) {
        return false;
    }
    const auto status = owner->readStatus();
    if (status.phase != ZornHfsRoot26::Phase::Registered || !status.registrationReturned ||
        status.device != selected) {
        return false;
    }
    auto mount = vnode_mount(root);
    if (!mount || !(vfs_flags(mount) & MNT_RDONLY) ||
        strcmp(vfs_statfs(mount)->f_fstypename, "hfs")) {
        return false;
    }
    auto device = vfs_devvp(mount);
    if (!device) {
        return false;
    }
    const bool selectedMount = vnode_specrdev(device) == selected;
    vnode_put(device);
    if (!selectedMount) {
        return false;
    }
    struct vfs_attr attributes;
    VFSATTR_INIT(&attributes);
    VFSATTR_WANTED(&attributes, f_uuid);
    if (vfs_getattr(mount, &attributes, vfs_context_kernel()) ||
        !VFSATTR_IS_SUPPORTED(&attributes, f_uuid) ||
        memcmp(attributes.f_uuid, ZornRootReadUuid26, sizeof(ZornRootReadUuid26))) {
        return false;
    }
    // Recheck the lifetime-pinned owner's state after the VFS call may sleep.
    if (!gHost.lock) {
        return false;
    }
    IOLockLock(gHost.lock);
    const bool healthy = gHost.ready && !gHost.poisoned && gHost.virt && gHost.dma;
    IOLockUnlock(gHost.lock);
    const auto current = owner->readStatus();
    return healthy && current.phase == ZornHfsRoot26::Phase::Registered && current.device == selected;
}
#endif

namespace {
using namespace ZornVerifiedRootRead26;
static_assert(BlockBytes == ZornRootReadOverlay447::BlockBytes);
static Groups verifiedRootGroups;

// The linked minicrypto provider leaves the legacy SHA256 and RSA hooks empty.
// Use the existing XNU SHA256 implementation directly.
void rootSha256(const void *bytes, size_t size, uint8_t *digest)
{
    const auto *algorithm = ccsha256_di();
    ccdigest_ctx_decl(32, 64, context);
    ccdigest_init(algorithm, context);
    ccdigest_update(algorithm, context, size, bytes);
    ccdigest_final(algorithm, context, digest);
}

bool openVerifiedRootRead(uint64_t size, uint8_t *scratch)
{
#if defined(ZORN26_SIGNED_ROOT_POLICY)
    if (!zornVerifyRootReadPolicy26(zornRootReadManifest26, ZornRootReadManifestBytes26,
        zornRootReadKey26, ZornRootReadMinimumGeneration26, ZornRootReadUuid26,
        ZornVerifiedRootTableBytes26, ZornVerifiedRootTableDigest26)) {
        return false;
    }
#endif
    return verifiedRootGroups.open(zornVerifiedRootTable26, ZornVerifiedRootTableBytes26,
        size, ZornVerifiedRootTableDigest26, scratch, rootSha256);
}
}
