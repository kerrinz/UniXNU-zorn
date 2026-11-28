/* Exercise the board's marker publication while the mount drains or I/O fails. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef int mount_t, vnode_t, vfs_context_t;
enum { NULLVP, DB, MARKER, VOLUME, CONTEXT };
enum { VNODE_LOOKUP_NOFOLLOW = 1, VDIR = 2, O_CREAT = 4, O_EXCL = 8,
       FWRITE = 16, O_NOFOLLOW = 32, MNT_WAIT = 1, MNT_VOLUME = 8 };
static const char native_staged_apps_marker[] = "/private/var/db/.zorn26-staged-apps-23G90";
enum step { LOOKUP = 1, RETAIN, SYNC_TREE, CREATE, SYNC_MARKER, CLOSE, SYNC_ENTRY };
static enum step calls[8], failure;
static unsigned count, refs, vnodes;
static bool wrong_volume, wrong_type, created, tree_on_disk, entry_on_disk;

static int operation(enum step which)
{
    assert(count < sizeof(calls) / sizeof(calls[0]));
    calls[count++] = which;
    return which == failure ? EIO : 0;
}

static int vnode_lookup(const char *path, int flags, vnode_t *node, vfs_context_t ctx)
{
    assert(!strcmp(path, "/private/var/db") && flags == VNODE_LOOKUP_NOFOLLOW && ctx == CONTEXT);
    int error = operation(LOOKUP);
    if (!error) { *node = DB; ++vnodes; }
    return error;
}
static mount_t vnode_mount(vnode_t node) { assert(node == DB); return VOLUME; }
static int vnode_vtype(vnode_t node) { assert(node == DB); return wrong_type ? 0 : VDIR; }
static bool zorn26_writable_data_mount(mount_t vol) { return vol == VOLUME && !wrong_volume; }
static void vnode_put(vnode_t node) { assert(node == DB && vnodes == 1); --vnodes; }

static int mount_iterref(mount_t vol, int locked)
{
    assert(vol == VOLUME && !locked && !refs && vnodes);
    int error = operation(RETAIN);
    if (!error) ++refs;
    return error;
}
static void mount_iterdrop(mount_t vol) { assert(vol == VOLUME && refs == 1 && !vnodes); --refs; }
static int VFS_SYNC(mount_t vol, int wait, vfs_context_t ctx)
{
    int expected = MNT_WAIT;
#ifdef ZORN_RETAINED_APFS_DATA
    expected |= MNT_VOLUME;
#endif
    assert(vol == VOLUME && refs == 1 && !vnodes && wait == expected && ctx == CONTEXT);
    int error = operation(created ? SYNC_ENTRY : SYNC_TREE);
    if (!error) {
        if (created) entry_on_disk = true;
        else tree_on_disk = true;
    }
    return error;
}
static int vnode_open(const char *path, int flags, int mode, int unused, vnode_t *node, vfs_context_t ctx)
{
    assert(!strcmp(path, native_staged_apps_marker) && ctx == CONTEXT && !unused &&
           flags == (O_CREAT | O_EXCL | FWRITE | O_NOFOLLOW) && mode == 0644 &&
           tree_on_disk && !created && !vnodes && refs == 1);
    int error = operation(CREATE);
    if (!error) { created = true; ++vnodes; *node = MARKER; }
    return error;
}
static int VNOP_FSYNC(vnode_t node, int wait, vfs_context_t ctx)
{
    assert(node == MARKER && wait == MNT_WAIT && ctx == CONTEXT && vnodes);
    return operation(SYNC_MARKER);
}
static int vnode_close(vnode_t node, int flags, vfs_context_t ctx)
{
    assert(node == MARKER && flags == FWRITE && ctx == CONTEXT && vnodes == 1);
    --vnodes;
    return operation(CLOSE);
}

#include "staging-commit.inc"

int main(void)
{
    for (int fail = 0; fail <= SYNC_ENTRY; ++fail) {
        failure = (enum step)fail;
        count = 0;
        created = tree_on_disk = entry_on_disk = false;
        int error = zorn26_commit_staged_apps(CONTEXT);
        assert(error == (failure == RETAIN ? EBUSY : fail ? EIO : 0));
        assert(count == (unsigned)(fail == SYNC_MARKER ? CLOSE : fail ? fail : SYNC_ENTRY));
        for (unsigned i = 0; i < count; ++i) assert((unsigned)calls[i] == i + 1);
        assert(!refs && !vnodes && entry_on_disk == !fail && (!created || tree_on_disk));
    }
    for (int i = 0; i < 2; ++i) {
        failure = 0; count = 0;
        wrong_volume = i == 0; wrong_type = i == 1;
        assert(zorn26_commit_staged_apps(CONTEXT) == EINVAL);
        assert(count == 1 && !refs && !vnodes);
    }
    puts("PASS staging publication order, mount lifetime and all seven error sites");
}
