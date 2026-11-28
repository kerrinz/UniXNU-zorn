/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Observe the existing fsctl backend. No control payload, file name, key,
 * user pointer or vnode pointer is retained; no native result is changed.
 * The caller owns a vnode iocount before entering fsctl_internal. That
 * function may release it, so all mount metadata is sampled beforehand.
 */
enum { ZORN_FSC_ACTORS = 2, ZORN_FSC_SLOTS = 16 };
typedef struct {
    unsigned actor, type, mount, flags;
    uint64_t command;
} ZornFsControlScope26;
typedef struct {
    uint64_t command, count;
    unsigned type, mount, flags;
    int error;
} ZornFsControlEntry26;
typedef struct {
    uint64_t calls, overflow;
    unsigned used;
    ZornFsControlEntry26 entries[ZORN_FSC_SLOTS];
} ZornFsControlData26;
static struct {
    unsigned gate, drops;
    ZornFsControlData26 data;
} zornFsControl26[ZORN_FSC_ACTORS];
static struct {
    unsigned busy, drops;
    ZornFsControlData26 data;
} zornFsControlFrozen26[ZORN_FSC_ACTORS];
static unsigned zornFsControlFrozenReady26;

static ZornFsControlScope26
zorn26_fsctl_prepare(vnode_t vp, uint64_t command)
{
    ZornFsControlScope26 s = {0};
    char actor[33];
    proc_selfname(actor, sizeof(actor));
    s.actor = !strcmp(actor, "usermanagerd") ? 1 : !strcmp(actor, "keybagd") ? 2 : 0;
    if (!s.actor) return s;
    s.command = command;
    mount_t mp = vp ? vnode_mount(vp) : NULL;
    if (mp) {
        const struct vfsstatfs *fs = vfs_statfs(mp);
        s.type = !strcmp(fs->f_fstypename, "hfs") ? 1 : !strcmp(fs->f_fstypename, "apfs") ? 2 : 3;
        s.mount = !strcmp(fs->f_mntonname, "/") ? 1 : !strcmp(fs->f_mntonname, "/private/var") ? 2 : 3;
        // vfs_statfs returns cached statistics; XNU fills user-visible flags
        // from mnt_flag separately. The public KPI masks that 32-bit field.
        s.flags = (unsigned)vfs_flags(mp);
    }
    return s;
}

static void
zorn26_fsctl_finish(const ZornFsControlScope26 *s, int error)
{
    if (!s->actor || s->actor > ZORN_FSC_ACTORS) return;
    const unsigned actor = s->actor - 1;
    unsigned empty = 0;
    if (!__atomic_compare_exchange_n(&zornFsControl26[actor].gate, &empty, 1,
            0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        __atomic_fetch_add(&zornFsControl26[actor].drops, 1, __ATOMIC_RELAXED);
        return;
    }
    ZornFsControlData26 *p = &zornFsControl26[actor].data;
    ++p->calls;
    unsigned i;
    for (i = 0; i < p->used; ++i) {
        ZornFsControlEntry26 *e = &p->entries[i];
        if (e->command == s->command && e->type == s->type && e->mount == s->mount &&
            e->flags == s->flags && e->error == error) { ++e->count; break; }
    }
    if (i == p->used) {
        if (p->used == ZORN_FSC_SLOTS) ++p->overflow;
        else p->entries[p->used++] = (ZornFsControlEntry26){
            .command = s->command, .count = 1, .type = s->type, .mount = s->mount,
            .flags = s->flags, .error = error};
    }
    __atomic_store_n(&zornFsControl26[actor].gate, 0, __ATOMIC_RELEASE);
}

/* Sole CDC consumer; two frozen fragments, independent of cadence readiness. */
unsigned
zorn26_native_fs_control_packet(char *out, unsigned cap, unsigned slot, unsigned part)
{
    if (!out || cap < 32 || part > 1 || (part && !zornFsControlFrozenReady26)) return 0;
    if (!zornFsControlFrozenReady26) {
        for (unsigned a = 0; a < ZORN_FSC_ACTORS; ++a) {
            unsigned empty = 0;
            zornFsControlFrozen26[a].busy = !__atomic_compare_exchange_n(&zornFsControl26[a].gate,
                &empty, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
            if (!zornFsControlFrozen26[a].busy) {
                zornFsControlFrozen26[a].data = zornFsControl26[a].data;
                __atomic_store_n(&zornFsControl26[a].gate, 0, __ATOMIC_RELEASE);
            }
            zornFsControlFrozen26[a].drops = __atomic_load_n(&zornFsControl26[a].drops, __ATOMIC_RELAXED);
        }
        zornFsControlFrozenReady26 = 1;
    }
    unsigned used = 0;
    for (unsigned a = 0; a < ZORN_FSC_ACTORS; ++a) {
        const ZornFsControlData26 *p = &zornFsControlFrozen26[a].data;
        int n = snprintf(out + used, cap - used, "K80 FCMETA26 %u %u %u %x %llx %llx %u\r\n",
            slot, a + 1, zornFsControlFrozen26[a].busy, zornFsControlFrozen26[a].drops,
            (unsigned long long)p->calls, (unsigned long long)p->overflow, p->used);
        if (n <= 0 || (unsigned)n >= cap - used) return 0;
        used += (unsigned)n;
        for (unsigned i = part * 8; i < (part + 1) * 8 && i < p->used; ++i) {
            const ZornFsControlEntry26 *e = &p->entries[i];
            n = snprintf(out + used, cap - used, "K80 FCALL26 %u %u %u %llx %d %u %u %08x %llx\r\n",
                slot, a + 1, i, (unsigned long long)e->command, e->error, e->type, e->mount,
                e->flags, (unsigned long long)e->count);
            if (n <= 0 || (unsigned)n >= cap - used) return 0;
            used += (unsigned)n;
        }
    }
    return used;
}
