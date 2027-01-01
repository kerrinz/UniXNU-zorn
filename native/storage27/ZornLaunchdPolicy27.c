// SPDX-License-Identifier: BSD-2-Clause-Patent
// Write launchd disabled.plist overrides on writable /private/var before /sbin/launchd starts.
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/proc_internal.h>
#include <sys/user.h>
#include <sys/sysproto.h>
#include <sys/fcntl.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/vnode.h>
#include <pexpert/device_tree.h>
#include <pexpert/pexpert.h>
#include <string.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/queue.h>
#include <kern/kalloc.h>
#include <libkern/zlib.h>
#include <mach/arm/thread_status.h>

static const char kPolicyHead[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>";
static const char kPolicyTail[] = "</dict></plist>\n";
static const char kLiteJobs[] =
    "com.apple.identityservicesd,com.apple.locationd,com.apple.CommCenter,"
    "com.apple.photoanalysisd,com.apple.mediaanalysisd,com.apple.mediastream.mstreamd,"
    "com.apple.icloud.searchpartyd,com.apple.findmy.findmybeaconingd,com.apple.financed,"
    "com.apple.softwareupdateservicesd,com.apple.ndoagent,com.apple.biomesyncd,"
    "com.apple.email.maild,com.apple.amsengagementd,com.apple.adid,com.apple.eyereliefd,"
    "com.apple.fairplayd.A2,com.apple.fairplayd.H2,com.apple.passd,com.apple.mobile.obliteration,com.apple.coreduetd,"
    "com.apple.PerfPowerServices,com.apple.PerfPowerServicesExtended,com.apple.perfpowermetricd,"
    "com.apple.siriinferenced,com.apple.siriknowledged,com.apple.siriactionsd,"
    "com.apple.duetexpertd,com.apple.modelcatalogd,com.apple.cameracaptured,"
    "com.apple.ReportMemoryException";

static char gPolicyBuf[4096];

static int append_disabled(const char *label, size_t len)
{
    if (!len) return 0;
    if (strlcat(gPolicyBuf, "<key>", sizeof(gPolicyBuf)) >= sizeof(gPolicyBuf)) return EINVAL;
    size_t cur = strlen(gPolicyBuf);
    if (cur + len + 1 >= sizeof(gPolicyBuf)) return EINVAL;
    memcpy(gPolicyBuf + cur, label, len);
    gPolicyBuf[cur + len] = '\0';
    if (strlcat(gPolicyBuf, "</key><true/>", sizeof(gPolicyBuf)) >= sizeof(gPolicyBuf)) return EINVAL;
    return 0;
}

extern int coachz_baseband_enabled(void) __attribute__((weak_import));
extern volatile int native_bindfs_boot_mount __attribute__((weak_import));
extern volatile int native_owner_boot_manifest_status __attribute__((weak_import));
extern uint8_t native_owner_boot_manifest_hash[48] __attribute__((weak_import));

static uint16_t zorn27_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t zorn27_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static voidpf zorn27_zalloc(voidpf opaque __unused, uInt items, uInt size)
{
    size_t body = (size_t)items * (size_t)size;
    if (body == 0 || body > (8u * 1024u * 1024u)) return NULL;
    size_t total = body + 8u;
    uint8_t *raw = (uint8_t *)kalloc_data(total, Z_WAITOK);
    if (!raw) return NULL;
    bzero(raw, total);
    memcpy(raw, &total, sizeof(total));
    return raw + 8u;
}

static void zorn27_zfree(voidpf opaque __unused, voidpf addr)
{
    if (!addr) return;
    uint8_t *raw = ((uint8_t *)addr) - 8u;
    size_t total = 0;
    memcpy(&total, raw, sizeof(total));
    if (total > 8u) kfree_data(raw, total);
}

static int zorn27_vn_read_exact(proc_t p, vfs_context_t ctx, vnode_t vp,
                                off_t off, uint8_t *buf, size_t len)
{
    size_t done = 0;
    while (done < len) {
        int chunk = (int)((len - done) > 262144u ? 262144u : (len - done));
        int resid = 0;
        int err = vn_rdwr(UIO_READ, vp, (caddr_t)(buf + done), chunk,
                          off + (off_t)done, UIO_SYSSPACE, IO_NOAUTH,
                          vfs_context_ucred(ctx), &resid, p);
        if (err) return err;
        int got = chunk - resid;
        if (got <= 0) return EIO;
        done += (size_t)got;
    }
    return 0;
}

static int zorn27_vn_write_exact(proc_t p, vfs_context_t ctx, vnode_t vp,
                                 off_t off, const uint8_t *buf, size_t len)
{
    size_t done = 0;
    while (done < len) {
        int chunk = (int)((len - done) > 262144u ? 262144u : (len - done));
        int resid = 0;
        int err = vn_rdwr(UIO_WRITE, vp, (caddr_t)(uintptr_t)(buf + done), chunk,
                          off + (off_t)done, UIO_SYSSPACE, IO_NOAUTH,
                          vfs_context_ucred(ctx), &resid, p);
        if (err || resid != 0) return err ? err : EIO;
        done += (size_t)chunk;
    }
    return 0;
}

static int zorn27_bb_extract_bbfw(proc_t p, user_addr_t scratch, vfs_context_t ctx,
                                  const char *zip_path, const char *dst_dir,
                                  unsigned *written, unsigned *same, unsigned *total_out)
{
    enum { kZipIoChunk = 65536u, kMaxCdSize = 65536u, kTailRead = 4096u };
    vnode_t zvp = NULLVP;
    uint8_t *tail = NULL;
    uint8_t *cd_buf = NULL;
    uint8_t *in_buf = NULL;
    uint8_t *out_buf = NULL;
    size_t cd_alloc = 0;
    int err = 0;

    err = vnode_open(zip_path, FREAD, 0, 0, &zvp, ctx);
    if (err || !zvp) return err ? err : ENOENT;

    struct vnode_attr va;
    VATTR_INIT(&va);
    VATTR_WANTED(&va, va_data_size);
    err = vnode_getattr(zvp, &va, ctx);
    if (err || !VATTR_IS_SUPPORTED(&va, va_data_size) || va.va_data_size < 22) {
        if (!err) err = EINVAL;
        goto out;
    }
    uint64_t zsize = (uint64_t)va.va_data_size;
    size_t tail_len = (zsize > kTailRead) ? kTailRead : (size_t)zsize;
    tail = (uint8_t *)kalloc_data(tail_len, Z_WAITOK);
    if (!tail) { err = ENOMEM; goto out; }
    err = zorn27_vn_read_exact(p, ctx, zvp, (off_t)(zsize - tail_len), tail, tail_len);
    if (err) goto out;

    size_t eocd = tail_len;
    for (size_t i = tail_len - 22; ; --i) {
        if (zorn27_le32(tail + i) == 0x06054b50u) {
            eocd = i;
            break;
        }
        if (i == 0) break;
    }
    if (eocd == tail_len) { err = EINVAL; goto out; }

    uint16_t cd_entries = zorn27_le16(tail + eocd + 10);
    uint32_t cd_size = zorn27_le32(tail + eocd + 12);
    uint32_t cd_offset = zorn27_le32(tail + eocd + 16);
    if (cd_entries == 0 || cd_size == 0 || cd_size > kMaxCdSize ||
        (uint64_t)cd_offset + (uint64_t)cd_size > zsize) {
        err = EINVAL;
        goto out;
    }
    cd_alloc = cd_size;
    cd_buf = (uint8_t *)kalloc_data(cd_alloc, Z_WAITOK);
    in_buf = (uint8_t *)kalloc_data(kZipIoChunk, Z_WAITOK);
    out_buf = (uint8_t *)kalloc_data(kZipIoChunk, Z_WAITOK);
    if (!cd_buf || !in_buf || !out_buf) { err = ENOMEM; goto out; }

    err = zorn27_vn_read_exact(p, ctx, zvp, (off_t)cd_offset, cd_buf, cd_size);
    if (err) goto out;

    size_t pos = 0;
    for (uint16_t idx = 0; idx < cd_entries; ++idx) {
        if (pos + 46 > cd_size || zorn27_le32(cd_buf + pos) != 0x02014b50u) {
            err = EINVAL;
            break;
        }
        uint16_t method = zorn27_le16(cd_buf + pos + 10);
        uint32_t comp_size = zorn27_le32(cd_buf + pos + 20);
        uint32_t uncomp_size = zorn27_le32(cd_buf + pos + 24);
        uint16_t name_len = zorn27_le16(cd_buf + pos + 28);
        uint16_t extra_len = zorn27_le16(cd_buf + pos + 30);
        uint16_t comment_len = zorn27_le16(cd_buf + pos + 32);
        uint32_t lh_offset = zorn27_le32(cd_buf + pos + 42);
        if (pos + 46 + name_len + extra_len + comment_len > cd_size) {
            err = EINVAL;
            break;
        }
        const char *ename = (const char *)(cd_buf + pos + 46);
        pos += 46 + name_len + extra_len + comment_len;

        if (name_len == 0 || ename[name_len - 1] == '/') continue;
        /* Reject path traversal and extract basename component. */
        size_t base_start = 0;
        int bad = 0;
        for (size_t k = 0; k < name_len; ++k) {
            if (ename[k] == '\0') { bad = 1; break; }
            if (ename[k] == '/') base_start = k + 1;
        }
        size_t base_len = name_len - base_start;
        if (bad || base_len == 0 || base_len >= 128) continue;
        if ((base_len == 1 && ename[base_start] == '.') ||
            (base_len == 2 && ename[base_start] == '.' && ename[base_start + 1] == '.')) {
            continue;
        }
        char bname[128];
        memcpy(bname, ename + base_start, base_len);
        bname[base_len] = '\0';

        if (total_out) (*total_out)++;

        char dst_path[256], part_path[256];
        int dn = snprintf(dst_path, sizeof(dst_path), "%s/%s", dst_dir, bname);
        int pn = snprintf(part_path, sizeof(part_path), "%s/%s.partial", dst_dir, bname);
        if (dn <= 0 || (size_t)dn >= sizeof(dst_path) || pn <= 0 || (size_t)pn >= sizeof(part_path)) {
            err = ENAMETOOLONG;
            break;
        }

        vnode_t evp = NULLVP;
        if (vnode_lookup(dst_path, VNODE_LOOKUP_NOFOLLOW, &evp, ctx) == 0 && evp) {
            struct vnode_attr eva;
            VATTR_INIT(&eva);
            VATTR_WANTED(&eva, va_data_size);
            int gerr = vnode_getattr(evp, &eva, ctx);
            vnode_put(evp);
            if (gerr == 0 && VATTR_IS_SUPPORTED(&eva, va_data_size) &&
                (uint64_t)eva.va_data_size == (uint64_t)uncomp_size) {
                if (same) (*same)++;
                continue;
            }
        }

        uint8_t lhdr[30];
        if ((uint64_t)lh_offset + 30 > zsize) { err = EINVAL; break; }
        err = zorn27_vn_read_exact(p, ctx, zvp, (off_t)lh_offset, lhdr, sizeof(lhdr));
        if (err) break;
        if (zorn27_le32(lhdr) != 0x04034b50u) { err = EINVAL; break; }
        uint16_t lh_name_len = zorn27_le16(lhdr + 26);
        uint16_t lh_extra_len = zorn27_le16(lhdr + 28);
        uint64_t data_off = (uint64_t)lh_offset + 30 + lh_name_len + lh_extra_len;
        if (data_off + comp_size > zsize) { err = EINVAL; break; }

        vnode_t ovp = NULLVP;
        err = vnode_open(part_path, O_CREAT | O_TRUNC | O_NOFOLLOW | FWRITE, 0644, 0, &ovp, ctx);
        if (err || !ovp) {
            if (!err) err = EIO;
            break;
        }

        uint64_t out_off = 0;
        if (method == 0) {
            uint64_t rem = comp_size;
            uint64_t roff = data_off;
            while (!err && rem > 0) {
                size_t chunk = (rem > kZipIoChunk) ? kZipIoChunk : (size_t)rem;
                err = zorn27_vn_read_exact(p, ctx, zvp, (off_t)roff, in_buf, chunk);
                if (!err) err = zorn27_vn_write_exact(p, ctx, ovp, (off_t)out_off, in_buf, chunk);
                roff += chunk;
                out_off += chunk;
                rem -= chunk;
            }
        } else if (method == 8) {
            z_stream zs;
            bzero(&zs, sizeof(zs));
            zs.zalloc = zorn27_zalloc;
            zs.zfree = zorn27_zfree;
            int zrc = inflateInit2(&zs, -MAX_WBITS);
            if (zrc != Z_OK) {
                err = EIO;
            } else {
                uint64_t rem = comp_size;
                uint64_t roff = data_off;
                int done_stream = 0;
                while (!err && !done_stream) {
                    if (zs.avail_in == 0 && rem > 0) {
                        size_t chunk = (rem > kZipIoChunk) ? kZipIoChunk : (size_t)rem;
                        err = zorn27_vn_read_exact(p, ctx, zvp, (off_t)roff, in_buf, chunk);
                        if (err) break;
                        roff += chunk;
                        rem -= chunk;
                        zs.next_in = in_buf;
                        zs.avail_in = (uInt)chunk;
                    }
                    zs.next_out = out_buf;
                    zs.avail_out = kZipIoChunk;
                    zrc = inflate(&zs, Z_NO_FLUSH);
                    size_t produced = kZipIoChunk - zs.avail_out;
                    if (produced > 0) {
                        err = zorn27_vn_write_exact(p, ctx, ovp, (off_t)out_off, out_buf, produced);
                        out_off += produced;
                    }
                    if (zrc == Z_STREAM_END) {
                        done_stream = 1;
                    } else if (zrc != Z_OK && zrc != Z_BUF_ERROR) {
                        err = EIO;
                    } else if (zrc == Z_BUF_ERROR && zs.avail_in == 0 && rem == 0 && produced == 0) {
                        err = EIO;
                    }
                }
                inflateEnd(&zs);
            }
        } else {
            err = ENOTSUP;
        }

        if (!err && out_off != (uint64_t)uncomp_size) err = EIO;
        if (!err) {
            struct vnode_attr ova;
            VATTR_INIT(&ova);
            VATTR_SET(&ova, va_uid, 0);
            VATTR_SET(&ova, va_gid, 0);
            VATTR_SET(&ova, va_mode, 0644);
            (void)vnode_setattr(ovp, &ova, ctx);
        }
        int cerr = vnode_close(ovp, FWRITE, ctx);
        if (!err) err = cerr;

        if (!err) {
            size_t plen = strlen(part_path) + 1;
            size_t dlen = strlen(dst_path) + 1;
            if (plen > 256 || dlen > 256) {
                err = ENAMETOOLONG;
            } else {
                err = copyout(part_path, scratch, plen);
                if (!err) err = copyout(dst_path, scratch + 0x200, dlen);
                if (!err) {
                    struct rename_args rreq = { .from = scratch, .to = scratch + 0x200 };
                    int32_t rres = 0;
                    err = rename(p, &rreq, &rres);
                }
            }
        }
        if (err) {
            if (strlen(part_path) + 1 <= 256 && copyout(part_path, scratch, strlen(part_path) + 1) == 0) {
                struct unlink_args ureq = { .path = scratch };
                int32_t ures = 0;
                (void)unlink(p, &ureq, &ures);
            }
            break;
        }
        if (written) (*written)++;
    }

out:
    if (out_buf) kfree_data(out_buf, kZipIoChunk);
    if (in_buf) kfree_data(in_buf, kZipIoChunk);
    if (cd_buf) kfree_data(cd_buf, cd_alloc);
    if (tail) kfree_data(tail, tail_len);
    if (zvp) (void)vnode_close(zvp, FREAD, ctx);
    return err;
}

static int zorn27_bb_mkdir(proc_t p, user_addr_t scratch, const char *path)
{
    vnode_t vp = NULLVP;
    if (vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, vfs_context_current()) == 0 && vp) {
        vnode_put(vp);
        return 0;
    }
    size_t len = strlen(path) + 1;
    if (len > 256) return ENAMETOOLONG;
    int err = copyout(path, scratch, len);
    if (err) return err;
    struct mkdir_args req = { .path = scratch, .mode = 0755 };
    int32_t res = 0;
    err = mkdir(p, &req, &res);
    return (err == EEXIST) ? 0 : err;
}

static int zorn27_bb_mkdirs(proc_t p, user_addr_t scratch, const char *path)
{
    char buf[256];
    size_t len = strlen(path);
    if (!len || len >= sizeof(buf)) return ENAMETOOLONG;
    memcpy(buf, path, len + 1);
    for (size_t i = 1; i < len; ++i) {
        if (buf[i] == '/') {
            buf[i] = '\0';
            int err = zorn27_bb_mkdir(p, scratch, buf);
            buf[i] = '/';
            if (err) return err;
        }
    }
    return zorn27_bb_mkdir(p, scratch, buf);
}

static int zorn27_bb_write_file(proc_t p, vfs_context_t ctx, const char *path,
                                const unsigned char *data, size_t size, mode_t mode)
{
    vnode_t vp = NULLVP;
    int err = vnode_open(path, O_CREAT | O_TRUNC | O_NOFOLLOW | FWRITE, (int)mode, 0, &vp, ctx);
    if (err || !vp) return err ? err : EIO;
    off_t off = 0;
    while ((size_t)off < size) {
        size_t remain = size - (size_t)off;
        int chunk = (int)(remain > 262144u ? 262144u : remain);
        int resid = 0;
        err = vn_rdwr(UIO_WRITE, vp, (caddr_t)(uintptr_t)(data + (size_t)off),
                      chunk, off, UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, p);
        if (err || resid != 0) {
            if (!err) err = EIO;
            break;
        }
        off += chunk;
    }
    if (!err) {
        struct vnode_attr va;
        VATTR_INIT(&va);
        VATTR_SET(&va, va_uid, 0);
        VATTR_SET(&va, va_gid, 0);
        VATTR_SET(&va, va_mode, mode);
        (void)vnode_setattr(vp, &va, ctx);
    }
    int cerr = vnode_close(vp, FWRITE, ctx);
    return err ? err : cerr;
}

static int zorn27_bb_write_if_changed(proc_t p, user_addr_t scratch, vfs_context_t ctx,
                                      const char *path, const unsigned char *data, size_t size,
                                      mode_t mode, unsigned *written, unsigned *same)
{
    vnode_t vp = NULLVP;
    int err = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
    if (err == 0 && vp) {
        struct vnode_attr va;
        VATTR_INIT(&va);
        VATTR_WANTED(&va, va_data_size);
        int gerr = vnode_getattr(vp, &va, ctx);
        vnode_put(vp);
        if (gerr == 0 && VATTR_IS_SUPPORTED(&va, va_data_size) && va.va_data_size == size) {
            if (same) (*same)++;
            return 0;
        }
        size_t plen = strlen(path) + 1;
        if (plen <= 256 && copyout(path, scratch, plen) == 0) {
            struct unlink_args ureq = { .path = scratch };
            int32_t ures = 0;
            (void)unlink(p, &ureq, &ures);
        }
    } else if (err != ENOENT) {
        return err;
    }
    err = zorn27_bb_write_file(p, ctx, path, data, size, mode);
    if (!err && written) (*written)++;
    return err;
}

static int zorn27_bb_mount_union(proc_t p, user_addr_t scratch, const char *source, const char *target)
{
    static const char fs_type[] = "bindfs";
    size_t slen = strlen(source) + 1;
    size_t tlen = strlen(target) + 1;
    if (slen > 256 || tlen > 256) return ENAMETOOLONG;
    const user_addr_t u_type = scratch + 0x200;
    const user_addr_t u_target = scratch + 0x220;
    const user_addr_t u_source = scratch + 0x340;
    int err = copyout(fs_type, u_type, sizeof(fs_type));
    if (!err) err = copyout(target, u_target, tlen);
    if (!err) err = copyout(source, u_source, slen);
    if (err) return err;
    struct mount_args req = {
        .type = u_type,
        .path = u_target,
        .flags = MNT_RDONLY | MNT_UNION,
        .data = u_source,
    };
    int32_t res = 0;
    if (&native_bindfs_boot_mount) native_bindfs_boot_mount = 1;
    err = mount(p, &req, &res);
    if (&native_bindfs_boot_mount) native_bindfs_boot_mount = 0;
    return err;
}

static int zorn27_bt_probe(const char *path)
{
    vnode_t vp = NULLVP;
    int err = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, vfs_context_current());
    if (!err) vnode_put(vp);
    return err;
}

/* Data and the shared Wi-Fi/BT launchd cache are installed before this hook.
 * Keep both stock job labels and paths out of the disabled overrides. */
static void zorn27_bt_mount(proc_t p, user_addr_t scratch)
{
    int enabled = 0;
    if (!PE_parse_boot_argn("bt", &enabled, sizeof(enabled)) || enabled != 1) return;
    static const char lib[] = "/private/var/ngpu/bt-userland/lib";
    static const char bin[] = "/private/var/ngpu/bt-userland/bin";
    if (zorn27_bt_probe("/private/var/ngpu/bt-userland/bin/QcaBluetooth.runtime")) return;
    int err = zorn27_bt_probe("/private/var/ngpu/bt-userland/bin/BlueTool");
    if (!err) err = zorn27_bt_probe("/private/var/ngpu/bt-userland/bin/bluetoothd");
    if (!err) err = zorn27_bt_probe("/private/var/ngpu/bt-userland/lib/QcaBTType0.dylib");
    if (!err) err = zorn27_bb_mount_union(p, scratch, lib, "/usr/lib");
    if (!err) err = zorn27_bt_probe("/usr/lib/dyld");
    if (!err) err = zorn27_bt_probe("/usr/lib/QcaBTType0.dylib");
    int bin_err = err ? ECANCELED : zorn27_bb_mount_union(p, scratch, bin, "/usr/sbin");
    if (!bin_err) bin_err = zorn27_bt_probe("/usr/sbin/notifyd");
    if (!bin_err) bin_err = zorn27_bt_probe("/usr/sbin/QcaBluetooth.runtime");
    printf("[ZORN27] bt: runtime lib=%d sbin=%d\n", err, bin_err);
}

static size_t zorn27_der_wrap(const uint8_t *tag, size_t tag_len,
                              const uint8_t *body, size_t body_len,
                              uint8_t *out, size_t cap)
{
    size_t len_bytes = 1u;
    if (body_len >= 0x80u) len_bytes = (body_len <= 0xffu) ? 2u : 3u;
    const size_t total = tag_len + len_bytes + body_len;
    if (total > cap) return 0u;
    memcpy(out, tag, tag_len);
    size_t pos = tag_len;
    if (body_len < 0x80u) {
        out[pos++] = (uint8_t)body_len;
    } else if (body_len <= 0xffu) {
        out[pos++] = 0x81u;
        out[pos++] = (uint8_t)body_len;
    } else {
        out[pos++] = 0x82u;
        out[pos++] = (uint8_t)(body_len >> 8);
        out[pos++] = (uint8_t)(body_len & 0xffu);
    }
    if (body_len && body) memcpy(out + pos, body, body_len);
    return total;
}

static size_t zorn27_der_u64(uint64_t val, uint8_t *out, size_t cap)
{
    uint8_t raw[9];
    size_t n = 0u;
    if (val == 0u) {
        raw[n++] = 0u;
    } else {
        uint8_t tmp[8];
        size_t k = 0u;
        while (val != 0u) {
            tmp[k++] = (uint8_t)(val & 0xffu);
            val >>= 8;
        }
        if (tmp[k - 1u] & 0x80u) raw[n++] = 0u;
        while (k > 0u) raw[n++] = tmp[--k];
    }
    const uint8_t tag = 0x02u;
    return zorn27_der_wrap(&tag, 1u, raw, n, out, cap);
}

static size_t zorn27_der_named(const char name[4], const uint8_t *val_der, size_t val_len,
                               uint8_t *out, size_t cap)
{
    uint8_t inner[256];
    if (6u + val_len > sizeof(inner)) return 0u;
    inner[0] = 0x16u; /* IA5String */
    inner[1] = 0x04u;
    memcpy(inner + 2u, name, 4u);
    memcpy(inner + 6u, val_der, val_len);

    uint8_t seq[264];
    const uint8_t seq_tag = 0x30u;
    const size_t seq_len = zorn27_der_wrap(&seq_tag, 1u, inner, 6u + val_len, seq, sizeof(seq));
    if (!seq_len) return 0u;

    uint32_t num = ((uint32_t)(uint8_t)name[0] << 24) | ((uint32_t)(uint8_t)name[1] << 16) |
                   ((uint32_t)(uint8_t)name[2] << 8) | (uint32_t)(uint8_t)name[3];
    uint8_t digits[8];
    size_t d = 0u;
    do {
        digits[d++] = (uint8_t)(num & 0x7fu);
        num >>= 7;
    } while (num != 0u);

    uint8_t ptag[10];
    size_t pt = 0u;
    ptag[pt++] = 0xffu; /* Private, constructed, high-tag-number */
    for (size_t i = d; i > 0u; --i) {
        ptag[pt++] = (uint8_t)(digits[i - 1u] | (i > 1u ? 0x80u : 0x00u));
    }
    return zorn27_der_wrap(ptag, pt, seq, seq_len, out, cap);
}

static size_t zorn27_bb_build_im4m(uint32_t board_id, uint32_t chip_id, uint64_t ecid,
                                   uint8_t *out, size_t cap)
{
    const struct {
        const char *name;
        uint64_t val;
    } items[5] = {
        { "BORD", (uint64_t)board_id },
        { "CEPO", 0u },
        { "CHIP", (uint64_t)chip_id },
        { "ECID", ecid },
        { "SDOM", 1u },
    };
    uint8_t props[256];
    size_t plen = 0u;
    for (unsigned i = 0; i < 5u; ++i) {
        uint8_t ival[16];
        const size_t ilen = zorn27_der_u64(items[i].val, ival, sizeof(ival));
        if (!ilen) return 0u;
        const size_t n = zorn27_der_named(items[i].name, ival, ilen, props + plen, sizeof(props) - plen);
        if (!n) return 0u;
        plen += n;
    }
    const uint8_t set_tag = 0x31u, seq_tag = 0x30u, oct_tag = 0x04u;
    uint8_t props_set[280], manp[320], manp_set[340], manb[380], manb_set[400];
    const size_t props_set_len = zorn27_der_wrap(&set_tag, 1u, props, plen, props_set, sizeof(props_set));
    const size_t manp_len = props_set_len ? zorn27_der_named("MANP", props_set, props_set_len, manp, sizeof(manp)) : 0u;
    const size_t manp_set_len = manp_len ? zorn27_der_wrap(&set_tag, 1u, manp, manp_len, manp_set, sizeof(manp_set)) : 0u;
    const size_t manb_len = manp_set_len ? zorn27_der_named("MANB", manp_set, manp_set_len, manb, sizeof(manb)) : 0u;
    const size_t manb_set_len = manb_len ? zorn27_der_wrap(&set_tag, 1u, manb, manb_len, manb_set, sizeof(manb_set)) : 0u;
    if (!manb_set_len) return 0u;
    uint8_t body[460];
    static const uint8_t im4m_hdr[9] = { 0x16u, 0x04u, 'I', 'M', '4', 'M', 0x02u, 0x01u, 0x00u };
    size_t blen = sizeof(im4m_hdr);
    memcpy(body, im4m_hdr, sizeof(im4m_hdr));
    if (blen + manb_set_len + 4u > sizeof(body)) return 0u;
    memcpy(body + blen, manb_set, manb_set_len);
    blen += manb_set_len;
    blen += zorn27_der_wrap(&oct_tag, 1u, NULL, 0u, body + blen, sizeof(body) - blen);
    blen += zorn27_der_wrap(&seq_tag, 1u, NULL, 0u, body + blen, sizeof(body) - blen);
    return zorn27_der_wrap(&seq_tag, 1u, body, blen, out, cap);
}

static int zorn27_bb_chown_dir(vfs_context_t ctx, const char *path, uid_t uid, gid_t gid, mode_t mode)
{
    vnode_t vp = NULLVP;
    int err = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
    if (err || !vp) return err ? err : ENOENT;
    struct vnode_attr va;
    VATTR_INIT(&va);
    VATTR_SET(&va, va_uid, uid);
    VATTR_SET(&va, va_gid, gid);
    VATTR_SET(&va, va_mode, mode);
    err = vnode_setattr(vp, &va, ctx);
    vnode_put(vp);
    return err;
}

static void zorn27_baseband_mount(proc_t p, user_addr_t scratch)
{
    if (&coachz_baseband_enabled && !coachz_baseband_enabled()) {
        return;
    }
    vfs_context_t ctx = vfs_context_current();

    static const char *const wireless_dirs[] = {
        "/private/var/wireless",
        "/private/var/wireless/Library",
        "/private/var/wireless/Library/Logs",
        "/private/var/wireless/Library/Caches",
        "/private/var/wireless/baseband_data",
        "/private/var/wireless/baseband_data/bbfs",
    };
    int bbfs_rc = 0;
    for (unsigned i = 0; i < sizeof(wireless_dirs) / sizeof(wireless_dirs[0]); ++i) {
        int err = zorn27_bb_mkdirs(p, scratch, wireless_dirs[i]);
        if (!err) err = zorn27_bb_chown_dir(ctx, wireless_dirs[i], 25u, 25u, 0755);
        if (err && !bbfs_rc) bbfs_rc = err;
    }
    (void)zorn27_bb_mkdirs(p, scratch, "/private/var/hardware/FactoryData/System/Library/Caches/com.apple.factorydata");

    static const char *const bbfs_stubs[] = {
        "/private/var/wireless/baseband_data/bbfs/cal.der",
        "/private/var/wireless/baseband_data/bbfs/prov.der",
        "/private/var/wireless/baseband_data/bbfs/pac.der",
        "/private/var/wireless/baseband_data/bbfs/bbpac.der",
    };
    for (unsigned i = 0; i < sizeof(bbfs_stubs) / sizeof(bbfs_stubs[0]); ++i) {
        vnode_t vp = NULLVP;
        if (vnode_lookup(bbfs_stubs[i], VNODE_LOOKUP_NOFOLLOW, &vp, ctx) == 0 && vp) {
            struct vnode_attr va;
            VATTR_INIT(&va);
            VATTR_WANTED(&va, va_data_size);
            int gerr = vnode_getattr(vp, &va, ctx);
            vnode_put(vp);
            if (gerr == 0 && VATTR_IS_SUPPORTED(&va, va_data_size) && va.va_data_size == 4u) {
                size_t plen = strlen(bbfs_stubs[i]) + 1;
                if (plen <= 256 && copyout(bbfs_stubs[i], scratch, plen) == 0) {
                    struct unlink_args ureq = { .path = scratch };
                    int32_t ures = 0;
                    int uerr = unlink(p, &ureq, &ures);
                    if (uerr && uerr != ENOENT && !bbfs_rc) bbfs_rc = uerr;
                }
            }
        }
    }

    int cl_rc = 0;
    static const char cc_log_plist[] = "/private/var/preferences/Logging/Subsystems/com.apple.CommCenter.plist";
    if (copyout(cc_log_plist, scratch, sizeof(cc_log_plist)) == 0) {
        struct unlink_args ureq = { .path = scratch };
        int32_t ures = 0;
        cl_rc = unlink(p, &ureq, &ures);
        if (cl_rc == ENOENT) cl_rc = 0;
    }

    int fw_rc = ENOENT;
    unsigned fw_written = 0, fw_same = 0, fw_total = 0;
    int standalone_rc = ENOENT;
    int preboot_rc = ENOENT;
    int ap_rc = ENOENT;
    int act_rc = ENOENT;
    int cr_rc = ENOENT;
    unsigned hash_len = 0;
    const uint8_t *hash_bytes = NULL;
    DTEntry chosen = NULL;
    const void *val = NULL;
    unsigned int val_len = 0;
    uint32_t board_id = 0x08u, chip_id = 0x8150u;
    uint64_t ecid = 1ULL;
    if (SecureDTLookupEntry(NULL, "/chosen", &chosen) == kSuccess) {
        if (SecureDTGetProperty(chosen, "board-id", &val, &val_len) == kSuccess && val && val_len >= 4) {
            memcpy(&board_id, val, 4);
        }
        if (SecureDTGetProperty(chosen, "chip-id", &val, &val_len) == kSuccess && val && val_len >= 4) {
            uint32_t tmp = 0;
            memcpy(&tmp, val, 4);
            if (tmp) chip_id = tmp;
        }
        if (SecureDTGetProperty(chosen, "unique-chip-id", &val, &val_len) == kSuccess && val && val_len >= 8) {
            uint64_t tmp = 0;
            memcpy(&tmp, val, 8);
            if (tmp) ecid = tmp;
        }
    }
    if (&native_owner_boot_manifest_status && &native_owner_boot_manifest_hash &&
        native_owner_boot_manifest_status == 0) {
        hash_bytes = native_owner_boot_manifest_hash;
        hash_len = 48u;
    } else if (chosen &&
               SecureDTGetProperty(chosen, "boot-manifest-hash", &val, &val_len) == kSuccess &&
               val && val_len > 0 && val_len <= 48) {
        hash_bytes = (const uint8_t *)val;
        hash_len = val_len;
    }

    char hash[97];
    hash[0] = '\0';
    if (hash_bytes && hash_len > 0 && hash_len <= 48) {
        for (unsigned i = 0; i < hash_len; ++i) {
            snprintf(hash + 2 * i, 3, "%02X", hash_bytes[i]);
        }
        /* Stage directly into /private/var/ngpu/preboot which native_cryptex_os_view()
         * already union-mounted onto /private/preboot — never shadow /private/preboot. */
        static const char ngpu_preboot[] = "/private/var/ngpu/preboot";
        static const char preboot_pt[] = "/private/preboot";
        static const char active_src[] = "/private/var/ngpu/preboot/active";
        static const char bbfw_zip[] = "/usr/standalone/update/Mav25.Release.bbfw";
        char fw_dir[224], point[224], ap_dir[224], ap_src[240];
        snprintf(fw_dir, sizeof(fw_dir), "%s/%s/usr/local/standalone/firmware/Baseband/Mav25", ngpu_preboot, hash);
        snprintf(point, sizeof(point), "%s/%s/usr/local/standalone/firmware/Baseband/Mav25", preboot_pt, hash);
        snprintf(ap_dir, sizeof(ap_dir), "%s/%s/System/Library/Caches", ngpu_preboot, hash);
        snprintf(ap_src, sizeof(ap_src), "%s/apticket.der", ap_dir);

        act_rc = zorn27_bb_mkdirs(p, scratch, ngpu_preboot);
        if (!act_rc) {
            unsigned aw = 0, as = 0;
            act_rc = zorn27_bb_write_if_changed(p, scratch, ctx, active_src,
                                                (const unsigned char *)hash, hash_len * 2u,
                                                0644, &aw, &as);
        }
        uint8_t apticket_der[512];
        size_t apticket_len = zorn27_bb_build_im4m(board_id, chip_id, ecid,
                                                   apticket_der, sizeof(apticket_der));
        ap_rc = apticket_len ? zorn27_bb_mkdirs(p, scratch, ap_dir) : ENOMEM;
        if (!ap_rc) {
            unsigned ap_written = 0, ap_same = 0;
            ap_rc = zorn27_bb_write_if_changed(p, scratch, ctx, ap_src,
                                               apticket_der, apticket_len,
                                               0644, &ap_written, &ap_same);
        }
        fw_rc = zorn27_bb_mkdirs(p, scratch, fw_dir);
        if (!fw_rc) {
            fw_rc = zorn27_bb_extract_bbfw(p, scratch, ctx, bbfw_zip, fw_dir,
                                           &fw_written, &fw_same, &fw_total);
        }

        /* Verify visibility through the existing /private/preboot union (zero nested mounts). */
        char check_path[256];
        snprintf(check_path, sizeof(check_path), "%s/Info.plist", point);
        vnode_t check = NULLVP;
        preboot_rc = vnode_lookup(check_path, 0, &check, ctx);
        if (!preboot_rc && check) vnode_put(check);
        if (!preboot_rc) {
            snprintf(check_path, sizeof(check_path), "%s/qdsp6sw.mbn", point);
            vnode_t qvp = NULLVP;
            preboot_rc = vnode_lookup(check_path, 0, &qvp, ctx);
            if (!preboot_rc && qvp) {
                struct vnode_attr qva;
                VATTR_INIT(&qva);
                VATTR_WANTED(&qva, va_data_size);
                int gerr = vnode_getattr(qvp, &qva, ctx);
                vnode_put(qvp);
                if (gerr || !VATTR_IS_SUPPORTED(&qva, va_data_size) || qva.va_data_size <= 100000000ULL) {
                    preboot_rc = gerr ? gerr : EIO;
                }
            }
        }
        snprintf(check_path, sizeof(check_path), "%s/%s/System/Library/Caches/apticket.der", preboot_pt, hash);
        vnode_t ap_check = NULLVP;
        ap_rc = vnode_lookup(check_path, 0, &ap_check, ctx);
        if (!ap_rc && ap_check) vnode_put(ap_check);
        vnode_t act_check = NULLVP;
        act_rc = vnode_lookup("/private/preboot/active", 0, &act_check, ctx);
        if (!act_rc && act_check) vnode_put(act_check);
        vnode_t cr_check = NULLVP;
        cr_rc = vnode_lookup("/private/preboot/Cryptexes/OS/System", 0, &cr_check, ctx);
        if (!cr_rc && cr_check) vnode_put(cr_check);

        static const char standalone_src[] = "/private/var/zorn/baseband/standalone";
        static const char standalone_fw[] = "/usr/standalone/firmware";
        static const char standalone_m25[] = "/usr/standalone/firmware/Baseband/Mav25";
        standalone_rc = fw_rc ? fw_rc :
            zorn27_bb_mkdirs(p, scratch, "/private/var/zorn/baseband/standalone/Baseband/Mav25");
        if (!standalone_rc) {
            standalone_rc = zorn27_bb_mount_union(p, scratch, standalone_src, standalone_fw);
        }
        if (!standalone_rc) {
            standalone_rc = zorn27_bb_mount_union(p, scratch, fw_dir, standalone_m25);
        }
        if (!standalone_rc) {
            vnode_t scheck = NULLVP;
            standalone_rc = vnode_lookup("/usr/standalone/firmware/Baseband/Mav25/Info.plist", 0, &scheck, ctx);
            if (!standalone_rc && scheck) vnode_put(scheck);
        }
    }

    printf("[ZORN27] BB mount: fw=%d w=%u s=%u tot=%u st=%d pb=%d ap=%d act=%d cr=%d cl=%d bbfs=%d h=%u\n",
           fw_rc, fw_written, fw_same, fw_total, standalone_rc, preboot_rc, ap_rc, act_rc, cr_rc, cl_rc, bbfs_rc, hash_len);
}

static int zorn27_bb_keep_job(const char *label, size_t len)
{
    static const char *const kKeep[] = {
        "com.apple.CommCenter",
        "com.apple.identityservicesd",
        "com.apple.locationd",
        "com.apple.PerfPowerServices",
        "com.apple.PerfPowerServicesExtended",
    };
    for (unsigned i = 0; i < sizeof(kKeep) / sizeof(kKeep[0]); ++i) {
        size_t klen = strlen(kKeep[i]);
        if (len == klen && memcmp(label, kKeep[i], klen) == 0) return 1;
    }
    return 0;
}

int zorn_boot_launchd_policy(void *process, uint64_t scratch)
{
    proc_t p = (proc_t)process;
    int disable_wdt = 0, lite = 0, mpss_boot = 0, bb_en = 0;
    PE_parse_boot_argn("disable-watchdogd", &disable_wdt, sizeof(disable_wdt));
    PE_parse_boot_argn("lite", &lite, sizeof(lite));
    PE_parse_boot_argn("zorn_mpss_boot", &mpss_boot, sizeof(mpss_boot));
    PE_parse_boot_argn("coachz-baseband", &bb_en, sizeof(bb_en));
    zorn27_bt_mount(p, (user_addr_t)scratch);
    const int keep_commcenter = (mpss_boot == 1 || bb_en == 1);
    if (disable_wdt != 1 && lite != 1) {
        if (keep_commcenter) {
            zorn27_baseband_mount(p, (user_addr_t)scratch);
        }
        return 0;
    }

    gPolicyBuf[0] = '\0';
    if (strlcat(gPolicyBuf, kPolicyHead, sizeof(gPolicyBuf)) >= sizeof(gPolicyBuf)) return EINVAL;
    if (disable_wdt == 1) {
        const char *w = "com.apple.watchdogd";
        if (append_disabled(w, strlen(w))) return EINVAL;
    }
    if (lite == 1) {
        for (const char *c = kLiteJobs; *c;) {
            const char *e = c;
            while (*e && *e != ',') ++e;
            size_t len = (size_t)(e - c);
            if (!(keep_commcenter && zorn27_bb_keep_job(c, len))) {
                if (append_disabled(c, len)) return EINVAL;
            }
            c = *e ? e + 1 : e;
        }
    }
    if (append_disabled("com.apple.nearbyd", strlen("com.apple.nearbyd"))) return EINVAL;
    if (strlcat(gPolicyBuf, kPolicyTail, sizeof(gPolicyBuf)) >= sizeof(gPolicyBuf)) return EINVAL;

    int error = 0, fd = -1;
    int32_t result = 0;
    const char *dir = "/private/var/db/com.apple.xpc.launchd";
    const char *plist = "/private/var/db/com.apple.xpc.launchd/disabled.plist";
    const char *marker = "/private/var/db/com.apple.xpc.launchd/disabled.migrated";

    if ((error = copyout(dir, scratch, strlen(dir) + 1)) != 0) goto done;
    struct mkdir_args md = { .path = scratch, .mode = 0755 };
    error = mkdir(p, &md, &result);
    if (error && error != EEXIST) goto done;

    if ((error = copyout(plist, scratch, strlen(plist) + 1)) != 0) goto done;
    struct open_args op = { .path = scratch, .flags = O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, .mode = 0644 };
    if ((error = open(p, &op, &result)) != 0) goto done;
    fd = result;

    for (size_t sent = 0, total = strlen(gPolicyBuf); sent < total;) {
        size_t piece = (total - sent < 0x1f0) ? (total - sent) : 0x1f0;
        if ((error = copyout(gPolicyBuf + sent, scratch + 0x200, piece)) != 0) goto done;
        struct write_args wr = { .fd = fd, .cbuf = scratch + 0x200, .nbyte = piece };
        user_ssize_t written = 0;
        if ((error = write(p, &wr, &written)) != 0) goto done;
        if (written != (user_ssize_t)piece) { error = EIO; goto done; }
        sent += piece;
    }
    struct fchown_args own = { .fd = fd, .uid = 0, .gid = 0 };
    if ((error = fchown(p, &own, &result)) != 0) goto done;
    struct fchmod_args chm = { .fd = fd, .mode = 0644 };
    if ((error = fchmod(p, &chm, &result)) != 0) goto done;
    struct fsync_args syn = { .fd = fd };
    if ((error = fsync(p, &syn, &result)) != 0) goto done;

done:
    if (fd >= 0) {
        struct close_args cl = { .fd = fd };
        int ce = sys_close(p, &cl, &result);
        if (!error) error = ce;
    }
    if (!error) {
        if ((error = copyout(marker, scratch, strlen(marker) + 1)) == 0) {
            struct open_args mo = { .path = scratch, .flags = O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, .mode = 0644 };
            error = open(p, &mo, &result);
            if (!error) {
                struct close_args cl = { .fd = result };
                error = sys_close(p, &cl, &result);
            } else if (error == EEXIST) {
                error = 0;
            }
        }
    }
    if (keep_commcenter) {
        zorn27_baseband_mount(p, (user_addr_t)scratch);
    }
    printf("[ZORN27] launchd policy: rc=%d wdt=%d lite=%d cc=%d bytes=%zu\n",
           error, disable_wdt, lite, keep_commcenter, strlen(gPolicyBuf));
    return error;
}

extern void proc_name(int pid, char *buf, int size);
extern task_t proc_task(proc_t p);
extern kern_return_t thread_getstatus_to_user(thread_t thread, int flavor, thread_state_t tstate,
                                              mach_msg_type_number_t *count, uint32_t flags);

extern int get_task_numacts(task_t t);
extern thread_t get_firstthread(task_t t);
extern vm_map_t get_task_map(task_t t);
extern kern_return_t vm_map_read_user(vm_map_t map, vm_map_offset_t src_addr, void *dst_p, vm_size_t size);

extern void *get_task_ipcspace(task_t t);
extern kern_return_t ipc_port_translate_send(void *space, mach_port_name_t name, void **portp);
extern pid_t ipc_port_get_receiver_task_locked(void *port, task_t *task);
extern void ipc_object_unlock(void *io);

static pid_t resolve_send_peer(task_t t, uint32_t name, char *buf, size_t len)
{
    buf[0] = 0;
    if (!t || !name) return -1;
    void *space = get_task_ipcspace(t);
    void *port = NULL;
    if (!space) return -1;
    if (ipc_port_translate_send(space, (mach_port_name_t)name, &port) != KERN_SUCCESS || !port) {
        return -1;
    }
    pid_t pid = ipc_port_get_receiver_task_locked(port, NULL);
    ipc_object_unlock(port);
    if (pid > 0) proc_name(pid, buf, (int)len);
    return pid;
}

static inline uint64_t strip_pac(uint64_t v)
{
    return v & 0x0000007fffffffffull;
}

static void dump_proc_detail(const char *tag, int pid)
{
    if (pid <= 0) return;
    proc_t p = proc_find(pid);
    if (!p) return;
    task_t t = proc_task(p);
    if (t) {
        uint64_t fp_mb = get_task_phys_footprint(t) >> 20;
        int nthr = get_task_numacts(t);
        uint64_t pc = 0, lr = 0, fp = 0, x0 = 0, x3 = 0;
        int64_t x16 = 0;
        uint64_t bt[6] = {0};
        thread_t th = get_firstthread(t);
        if (th != THREAD_NULL) {
            arm_thread_state64_t ts;
            mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
            bzero(&ts, sizeof(ts));
            (void)thread_getstatus_to_user(th, ARM_THREAD_STATE64, (thread_state_t)&ts, &cnt, 0);
            pc = strip_pac(ts.pc);
            lr = strip_pac(ts.lr);
            fp = strip_pac(ts.fp);
            x0 = ts.x[0];
            x3 = ts.x[3];
            x16 = (int64_t)ts.x[16];
            vm_map_t map = get_task_map(t);
            uint64_t cur = fp;
            for (int i = 0; i < 6 && map && cur >= 0x100000000ull && (cur & 7ull) == 0; ++i) {
                uint64_t frame[2] = {0, 0};
                if (vm_map_read_user(map, (vm_map_offset_t)cur, frame, sizeof(frame)) != KERN_SUCCESS) {
                    break;
                }
                bt[i] = strip_pac(frame[1]);
                uint64_t next = strip_pac(frame[0]);
                if (next <= cur || next - cur > 0x100000ull) break;
                cur = next;
            }
        }
        printf("[ZORN27] %s[%d] fp=%lluMB thr=%d x16=%lld x0=0x%llx x3=0x%llx pc=0x%llx lr=0x%llx bt=%llx,%llx,%llx,%llx,%llx,%llx\n",
               tag, pid, (unsigned long long)fp_mb, nthr,
               (long long)x16, (unsigned long long)x0, (unsigned long long)x3,
               (unsigned long long)pc, (unsigned long long)lr,
               (unsigned long long)bt[0], (unsigned long long)bt[1], (unsigned long long)bt[2],
               (unsigned long long)bt[3], (unsigned long long)bt[4], (unsigned long long)bt[5]);
    }
    proc_rele(p);
}

static pid_t dump_active_threads(const char *tag, int pid)
{
    pid_t first_peer = -1;
    if (pid <= 0) return -1;
    proc_t sp = proc_find(pid);
    if (!sp) return -1;
    task_t st = proc_task(sp);
    vm_map_t smap = st ? get_task_map(st) : VM_MAP_NULL;
    thread_t ths[16];
    int nths = 0;
    proc_lock(sp);
    struct uthread *ut = NULL;
    TAILQ_FOREACH(ut, &sp->p_uthlist, uu_list) {
        if (nths >= 16) break;
        thread_t th = get_machthread(ut);
        if (th != THREAD_NULL) {
            thread_reference(th);
            ths[nths++] = th;
        }
    }
    proc_unlock(sp);
    for (int ti = 0; ti < nths; ++ti) {
        arm_thread_state64_t ts;
        mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
        bzero(&ts, sizeof(ts));
        (void)thread_getstatus_to_user(ths[ti], ARM_THREAD_STATE64, (thread_state_t)&ts, &cnt, 0);
        int64_t x16 = (int64_t)ts.x[16];
        if (x16 == 368 || (ts.pc == 0 && ts.lr == 0)) {
            thread_deallocate(ths[ti]);
            continue;
        }
        char peer[32];
        pid_t ppid = -1;
        char kev_info[64];
        kev_info[0] = 0;
        if (x16 == -47 && (uint32_t)ts.x[3] != 0) {
            ppid = resolve_send_peer(st, (uint32_t)ts.x[3], peer, sizeof(peer));
            if (ppid > 1 && ppid != pid && first_peer < 0) first_peer = ppid;
        } else if (x16 == 375 && ts.x[2] >= 1 && smap && ts.x[1] >= 0x100000000ull) {
            struct { uint64_t ident; int16_t filter; uint16_t flags; int32_t qos; uint64_t udata; uint32_t fflags; uint32_t xflags; } kev;
            bzero(&kev, sizeof(kev));
            if (vm_map_read_user(smap, (vm_map_offset_t)strip_pac(ts.x[1]), &kev, sizeof(kev)) == KERN_SUCCESS) {
                snprintf(kev_info, sizeof(kev_info), " kev(id=0x%llx f=%d fl=0x%x ff=0x%x)",
                         (unsigned long long)kev.ident, (int)kev.filter,
                         (unsigned)kev.flags, (unsigned)kev.fflags);
                if (kev.filter == -8 && (uint32_t)kev.ident != 0) {
                    ppid = resolve_send_peer(st, (uint32_t)kev.ident, peer, sizeof(peer));
                    if (ppid > 1 && ppid != pid && first_peer < 0) first_peer = ppid;
                } else {
                    peer[0] = 0;
                }
            } else {
                peer[0] = 0;
            }
        } else {
            peer[0] = 0;
        }
        uint64_t bt[4] = {0};
        uint64_t cur = strip_pac(ts.fp);
        for (int bi = 0; bi < 4 && smap && cur >= 0x100000000ull && (cur & 7ull) == 0; ++bi) {
            uint64_t fr[2] = {0, 0};
            if (vm_map_read_user(smap, (vm_map_offset_t)cur, fr, sizeof(fr)) != KERN_SUCCESS) break;
            bt[bi] = strip_pac(fr[1]);
            uint64_t nxt = strip_pac(fr[0]);
            if (nxt <= cur || nxt - cur > 0x100000ull) break;
            cur = nxt;
        }
        printf("[ZORN27] %s.t%d x16=%lld x0=0x%llx x2=0x%llx x3=0x%llx peer=%d(%s)%s pc=0x%llx lr=0x%llx bt=%llx,%llx,%llx,%llx\n",
               tag, ti, (long long)x16,
               (unsigned long long)ts.x[0], (unsigned long long)ts.x[2], (unsigned long long)ts.x[3],
               (int)ppid, peer[0] ? peer : "-", kev_info,
               (unsigned long long)strip_pac(ts.pc), (unsigned long long)strip_pac(ts.lr),
               (unsigned long long)bt[0], (unsigned long long)bt[1],
               (unsigned long long)bt[2], (unsigned long long)bt[3]);
        thread_deallocate(ths[ti]);
    }
    proc_rele(sp);
    return first_peer;
}

extern volatile int32_t zorn_audio_svc_stats[8] __attribute__((weak_import));
extern volatile int native_gestalt_cache_status __attribute__((weak_import));

void zorn_proc_probe27(void)
{
    static int amx_dumps = 0;
    static int cc_dumps = 0;
    static int abm_dumps = 0;
    int total = 0;
    int sb = -1, bb = -1, setup = -1, lsd = -1, dm = -1, pb = -1, isa = -1;
    int amx = -1, ms = -1, ca = -1, cc = -1, abm = -1;
    char name[32];
    for (int pid = 1; pid <= 768; ++pid) {
        proc_t p = proc_find(pid);
        if (!p) continue;
        total++;
        name[0] = 0;
        proc_name(pid, name, (int)sizeof(name));
        if (strcmp(name, "SpringBoard") == 0) sb = pid;
        else if (strcmp(name, "backboardd") == 0) bb = pid;
        else if (strcmp(name, "Setup") == 0) setup = pid;
        else if (strcmp(name, "lsd") == 0) lsd = pid;
        else if (strncmp(name, "com.apple.datami", 16) == 0 || strcmp(name, "datamigrator") == 0) dm = pid;
        else if (strcmp(name, "PosterBoard") == 0) pb = pid;
        else if (strncmp(name, "iconservicesagen", 16) == 0) isa = pid;
        else if (strcmp(name, "audiomxd") == 0) amx = pid;
        else if (strcmp(name, "mediaserverd") == 0) ms = pid;
        else if (strcmp(name, "coreaudiod") == 0) ca = pid;
        else if (strcmp(name, "CommCenter") == 0) cc = pid;
        else if (strcmp(name, "abm-helper") == 0) abm = pid;
        proc_rele(p);
    }
    int gs = &native_gestalt_cache_status ? native_gestalt_cache_status : -99;
    printf("[ZORN27] procs=%d SB=%d bb=%d Setup=%d lsd=%d dm=%d PB=%d icon=%d amx=%d ms=%d ca=%d cc=%d abm=%d gs=%d\n",
           total, sb, bb, setup, lsd, dm, pb, isa, amx, ms, ca, cc, abm, gs);
    dump_proc_detail("SB", sb);
    (void)dump_active_threads("SB", sb);
    dump_proc_detail("bb", bb);
    if (cc > 0 && cc_dumps < 3) {
        cc_dumps++;
        dump_proc_detail("CC", cc);
        (void)dump_active_threads("CC", cc);
    }
    if (abm > 0) {
        dump_proc_detail("ABM", abm);
        if (abm_dumps < 3) {
            abm_dumps++;
            (void)dump_active_threads("ABM", abm);
        }
    }
    if (amx > 0 && (&zorn_audio_svc_stats ? zorn_audio_svc_stats[1] : 0) == 0 && amx_dumps < 2) {
        amx_dumps++;
        dump_proc_detail("amx", amx);
        (void)dump_active_threads("amx", amx);
    }
    if (lsd > 0) {
        dump_proc_detail("lsd", lsd);
        pid_t lsd_peer = dump_active_threads("lsd", lsd);
        if (lsd_peer > 1 && lsd_peer != sb && lsd_peer != bb) {
            char pname[32];
            pname[0] = 0;
            proc_name(lsd_peer, pname, (int)sizeof(pname));
            dump_proc_detail(pname[0] ? pname : "peer", lsd_peer);
            (void)dump_active_threads(pname[0] ? pname : "peer", lsd_peer);
        }
    }
}
