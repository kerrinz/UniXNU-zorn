/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Compile with the generated fixture header and the production probe. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/types.h>

typedef const char *vnode_t;
typedef unsigned vfs_context_t;
struct test_uio { int offset, length, count; user_addr_t base; bool user; };
typedef struct test_uio *uio_t;
#define MIN(a, b) ((a) < (b) ? (a) : (b))
static const char *actor = "cfprefsd";
static bool fault;
static const char *vnode_getname(vnode_t v) { return strrchr(v, '/') + 1; }
static void vnode_putname(const char *v) { (void)v; }
static void proc_selfname(char *out, size_t size) { strlcpy(out, actor, size); }
static uid_t kauth_cred_getuid(unsigned uid) { return uid; }
static unsigned vfs_context_ucred(unsigned uid) { return uid; }
static int vn_getpath_ext(vnode_t v, void *unused, char *p, size_t *n, int flags)
{ (void)unused; (void)flags; return strlcpy(p, v, *n) >= *n; }
static int uio_offset(uio_t u) { return u->offset; }
static int uio_resid(uio_t u) { return u->length; }
static int uio_iovcnt(uio_t u) { return u->count; }
static unsigned uio_curriovlen(uio_t u) { return (unsigned)u->length; }
static user_addr_t uio_curriovbase(uio_t u) { return u->base; }
static bool uio_isuserspace(uio_t u) { return u->user; }
static int copyin(user_addr_t ptr, void *out, size_t n)
{ if (fault) return 1; memcpy(out, (const void *)ptr, n); return 0; }
#include "ZornSessionRead26.inc"

int main(void)
{
    unsigned char bytes[ZORN_PREF_BYTES];
    for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = (unsigned char)i;
    const char *path = "/private/var/mobile/Library/Preferences/com.apple.springboard.plist";
    struct test_uio u = {0, sizeof(bytes), 1, (uintptr_t)bytes, true};
    assert(!zorn_preference_actor("/var/root/Library/Preferences/com.apple.springboard.plist", 501));
    assert(!zorn_preference_actor(path, 33));
    assert(zorn_preference_actor(path, 0) == (1u << 10));
    actor = "SpringBoard";
    assert(zorn_preference_actor(path, 501) == (1u << 5));
    actor = "lsd"; assert(!zorn_preference_actor(path, 501));
    actor = "cfprefsd";
    u.offset = 1; assert(!zorn_preference_begin(path, &u, 501).actor);
    u.offset = 0; u.user = false; assert(!zorn_preference_begin(path, &u, 501).actor);
    u.user = true; u.count = 2; assert(!zorn_preference_begin(path, &u, 501).address);
    u.count = 1;
    struct zorn_preference_read read = zorn_preference_begin(path, &u, 501);
    assert(read.address == (uintptr_t)bytes && read.actor == 1);
    zorn_preference_complete(read, 1, sizeof(bytes));
    zorn_preference_complete(read, 0, 0);
    assert(!zorn26_preference_events());
    zorn_preference_complete(read, 0, 1); assert(zorn26_preference_events() == 2);
    bytes[0] ^= 1;
    zorn_preference_complete(read, 0, sizeof(bytes)); assert(zorn26_preference_events() == 6);
    bytes[0] ^= 1; fault = true;
    zorn_preference_complete(read, 0, sizeof(bytes)); assert(zorn26_preference_events() == 22);
    fault = false;
    zorn_preference_complete(read, 0, sizeof(bytes)); assert(zorn26_preference_events() == 30);
    return 0;
}
