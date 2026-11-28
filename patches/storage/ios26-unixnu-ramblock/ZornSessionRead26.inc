/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <libkern/crypto/sha2.h>
#include "ZornSessionReadInput26.h"

static unsigned zornPreferenceEvents;

unsigned
zorn26_preference_events(void)
{
    return __atomic_load_n(&zornPreferenceEvents, __ATOMIC_RELAXED);
}

/* Each five-bit group records open, positive read, whole-file-sized read,
 * matching SHA-256, and observer copy failure. Only the mask leaves the kernel. */
static unsigned
zorn_preference_actor(vnode_t vp, vfs_context_t ctx)
{
    const char *name = vnode_getname(vp);
    if (!name) return 0;
    bool selected = !strcmp(name, "com.apple.springboard.plist");
    vnode_putname(name);
    if (!selected) return 0;
    char process[33];
    proc_selfname(process, sizeof(process));
    uid_t uid = kauth_cred_getuid(vfs_context_ucred(ctx));
    unsigned actor;
    if (uid == 501 && !strcmp(process, "cfprefsd")) actor = 1u;
    else if (uid == 501 && !strcmp(process, "SpringBoard")) actor = 1u << 5;
    else if (uid == 0 && !strcmp(process, "cfprefsd")) actor = 1u << 10;
    else return 0;
    char path[192];
    size_t size = sizeof(path);
    if (vn_getpath_ext(vp, NULL, path, &size, 0)) return 0;
    return (!strcmp(path, "/private/var/mobile/Library/Preferences/com.apple.springboard.plist") ||
            !strcmp(path, "/var/mobile/Library/Preferences/com.apple.springboard.plist")) ? actor : 0;
}

struct zorn_preference_read {
    unsigned actor;
    user_addr_t address;
};

static struct zorn_preference_read
zorn_preference_begin(vnode_t vp, uio_t uio, vfs_context_t ctx)
{
    struct zorn_preference_read read = {0};
    if (uio_offset(uio) || !uio_isuserspace(uio) || uio_resid(uio) <= 0) return read;
    read.actor = zorn_preference_actor(vp, ctx);
    if (read.actor && uio_iovcnt(uio) == 1 && uio_curriovlen(uio) >= ZORN_PREF_BYTES)
        read.address = uio_curriovbase(uio);
    return read;
}

static void
zorn_preference_complete(struct zorn_preference_read read, int error, user_ssize_t delivered)
{
    if (!read.actor || error || delivered <= 0) return;
    unsigned events = read.actor << 1;
    if (delivered == ZORN_PREF_BYTES) {
        events |= read.actor << 2;
        if (read.address && !(zorn26_preference_events() & (read.actor << 3))) {
            SHA256_CTX hash;
            uint8_t chunk[128], digest[SHA256_DIGEST_LENGTH];
            SHA256_Init(&hash);
            unsigned done = 0;
            while (done < ZORN_PREF_BYTES) {
                unsigned size = MIN(sizeof(chunk), ZORN_PREF_BYTES - done);
                if (copyin(read.address + done, chunk, size)) {
                    events |= read.actor << 4;
                    break;
                }
                SHA256_Update(&hash, chunk, size);
                done += size;
            }
            if (done == ZORN_PREF_BYTES) {
                SHA256_Final(digest, &hash);
                if (!memcmp(digest, zornPreferenceDigest, sizeof(digest))) events |= read.actor << 3;
            }
        }
    }
    __atomic_fetch_or(&zornPreferenceEvents, events, __ATOMIC_RELAXED);
}
