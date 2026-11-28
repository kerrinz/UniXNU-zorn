/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Bounded observation of original usermanagerd/keybagd stdout and stderr.
 * Included in sys_generic.c. It neither redirects output nor changes a write
 * result. No task/file/vnode pointer survives the syscall. Like the existing
 * ordinary-log adapter, copyin occurs after the native write: another thread
 * can modify that memory, so these are diagnostic samples, not an exact audit.
 */
enum { ZORN_BOOT_OUTPUT_BYTES = 3072, ZORN_BOOT_SAMPLE_BYTES = 1024,
       ZORN_BOOT_OUTPUT_IOVS = 16 };
typedef struct {
    user_addr_t base[ZORN_BOOT_OUTPUT_IOVS];
    user_size_t size[ZORN_BOOT_OUTPUT_IOVS];
    uint64_t total;
    unsigned actor, fd, count, valid;
} ZornNativeBootWrite26;
typedef struct {
    uint64_t calls, consumed, copied, evicted;
    unsigned used, fds, invalid, copyErrors, writeErrors, lastError;
    unsigned char bytes[ZORN_BOOT_OUTPUT_BYTES];
} ZornNativeBootOutput26;
static struct {
    unsigned gate, dropped;
    ZornNativeBootOutput26 output;
} zornBootOutput26[2];
/* The sole CDC consumer freezes both actors once. Later writes cannot splice
 * different generations into the two transport fragments. No large stack copy. */
static struct {
    ZornNativeBootOutput26 output;
    unsigned busy, drops;
} zornBootFrozen26[2];
static unsigned zornBootFrozenReady26;

static void zorn26_boot_output_prepare(int fd, uio_t uio, ZornNativeBootWrite26 *out)
{
    *out = (ZornNativeBootWrite26){0};
    if ((fd != 1 && fd != 2) || !uio_isuserspace(uio)) return;
    char name[32] = {0};
    proc_selfname(name, sizeof(name));
    out->actor = !strcmp(name, "usermanagerd") ? 1 : !strcmp(name, "keybagd") ? 2 : 0;
    if (!out->actor) return;
    out->fd = (unsigned)fd;
    int count = uio_iovcnt(uio);
    if (count < 1 || count > ZORN_BOOT_OUTPUT_IOVS) return;
    for (int i = 0; i < count; ++i) {
        if (uio_getiov(uio, i, &out->base[i], &out->size[i]) ||
            out->base[i] > UINT64_MAX - out->size[i] ||
            out->total > UINT64_MAX - out->size[i]) return;
        out->total += out->size[i];
    }
    out->count = (unsigned)count;
    out->valid = 1;
}

static void zorn26_boot_output_finish(const ZornNativeBootWrite26 *s,
    user_ssize_t consumed, int nativeError)
{
    if (!s->actor) return;
    unsigned char bytes[ZORN_BOOT_SAMPLE_BYTES];
    unsigned used = 0, copyError = 0;
    const unsigned invalid = !s->valid || consumed < 0 || (uint64_t)consumed > s->total;
    if (!invalid && consumed > 0) {
        uint64_t remaining = (uint64_t)consumed;
        uint64_t skip = remaining > sizeof(bytes) ? remaining - sizeof(bytes) : 0;
        for (unsigned i = 0; i < s->count && remaining; ++i) {
            uint64_t n = s->size[i] < remaining ? s->size[i] : remaining;
            remaining -= n;
            if (skip >= n) { skip -= n; continue; }
            uint64_t at = skip, take = n - skip;
            skip = 0;
            if (take > sizeof(bytes) - used) { copyError = 1; break; }
            if (copyin(s->base[i] + at, bytes + used, (size_t)take)) {
                copyError = 1; break;
            }
            used += (unsigned)take;
        }
        if (copyError) used = 0; /* Never splice a partial failed sample. */
    }
    const unsigned actor = s->actor - 1;
    unsigned empty = 0;
    if (!__atomic_compare_exchange_n(&zornBootOutput26[actor].gate, &empty, 1,
            0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        __atomic_fetch_add(&zornBootOutput26[actor].dropped, 1, __ATOMIC_RELAXED);
        return;
    }
    ZornNativeBootOutput26 *p = &zornBootOutput26[actor].output;
    const unsigned limit = actor ? ZORN_BOOT_OUTPUT_BYTES : 512;
    ++p->calls;
    p->fds |= 1u << s->fd;
    p->invalid += invalid;
    p->copyErrors += copyError;
    if (nativeError) { ++p->writeErrors; p->lastError = (unsigned)nativeError; }
    if (!invalid && consumed > 0) p->consumed += (uint64_t)consumed;
    if (used) {
        const unsigned trim = used > limit ? used - limit : 0;
        used -= trim;
        unsigned keep = p->used < limit - used ? p->used : limit - used;
        p->evicted += p->used - keep + (uint64_t)consumed - used;
        memmove(p->bytes, p->bytes + p->used - keep, keep);
        memcpy(p->bytes + keep, bytes + trim, used);
        p->used = keep + used;
        p->copied += used;
    }
    __atomic_store_n(&zornBootOutput26[actor].gate, 0, __ATOMIC_RELEASE);
}

/* Two dedicated 3072-byte CDC packets; caller adds boot identity and trailer.
 * Meta fields: slot actor busy calls consumed copied evicted used fd-mask
 * invalid-copy-layout copy-errors write-errors last-errno lock-drops.
 * The usermanagerd/keybagd chunks are at most 256/1536 bytes respectively.
 */
unsigned zorn26_native_boot_output_packet(char *out, unsigned cap, unsigned slot, unsigned part)
{
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (!out || cap < 32 || part > 1 || (part && !zornBootFrozenReady26)) return 0;
    if (!zornBootFrozenReady26) {
        for (unsigned actor = 0; actor < 2; ++actor) {
            unsigned empty = 0;
            zornBootFrozen26[actor].busy = !__atomic_compare_exchange_n(&zornBootOutput26[actor].gate,
                &empty, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
            if (!zornBootFrozen26[actor].busy) {
                zornBootFrozen26[actor].output = zornBootOutput26[actor].output;
                __atomic_store_n(&zornBootOutput26[actor].gate, 0, __ATOMIC_RELEASE);
            }
            zornBootFrozen26[actor].drops = __atomic_load_n(&zornBootOutput26[actor].dropped, __ATOMIC_RELAXED);
        }
        zornBootFrozenReady26 = 1;
    }
    unsigned used = 0;
    for (unsigned actor = 0; actor < 2; ++actor) {
        const ZornNativeBootOutput26 *s = &zornBootFrozen26[actor].output;
        int n = snprintf(out + used, cap - used,
            "K80 NOUT26 %u %u %u %llx %llx %llx %llx %x %x %x %x %x %x %x\r\n",
            slot, actor + 1, zornBootFrozen26[actor].busy,
            (unsigned long long)s->calls, (unsigned long long)s->consumed,
            (unsigned long long)s->copied, (unsigned long long)s->evicted, s->used, s->fds,
            s->invalid, s->copyErrors, s->writeErrors, s->lastError, zornBootFrozen26[actor].drops);
        if (n <= 0 || (unsigned)n >= cap - used) return 0;
        used += (unsigned)n;
        const unsigned chunk = actor ? 1536 : 256;
        const unsigned offset = part * chunk < s->used ? part * chunk : s->used;
        const unsigned size = s->used - offset < chunk ? s->used - offset : chunk;
        n = snprintf(out + used, cap - used, "K80 NDATA26B %u %u %u ", slot, actor + 1, offset);
        if (n <= 0 || (unsigned)n >= cap - used) return 0;
        used += (unsigned)n;
        if (cap - used <= 4 * ((size + 2) / 3) + 2) return 0;
        for (unsigned i = 0; i < size; i += 3) {
            unsigned remaining = size - i;
            uint32_t v = ((uint32_t)s->bytes[offset + i]) << 16;
            if (remaining > 1) v |= ((uint32_t)s->bytes[offset + i + 1]) << 8;
            if (remaining > 2) v |= s->bytes[offset + i + 2];
            out[used++] = alphabet[(v >> 18) & 63];
            out[used++] = alphabet[(v >> 12) & 63];
            out[used++] = remaining > 1 ? alphabet[(v >> 6) & 63] : '=';
            out[used++] = remaining > 2 ? alphabet[v & 63] : '=';
        }
        out[used++] = '\r'; out[used++] = '\n'; out[used] = 0;
    }
    return used;
}
