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
#include <pexpert/pexpert.h>
#include <string.h>
#include <kern/task.h>
#include <kern/thread.h>
#include <kern/queue.h>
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

int zorn_boot_launchd_policy(void *process, uint64_t scratch)
{
    proc_t p = (proc_t)process;
    int disable_wdt = 0, lite = 0;
    PE_parse_boot_argn("disable-watchdogd", &disable_wdt, sizeof(disable_wdt));
    PE_parse_boot_argn("lite", &lite, sizeof(lite));
    if (disable_wdt != 1 && lite != 1) {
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
            if (append_disabled(c, (size_t)(e - c))) return EINVAL;
            c = *e ? e + 1 : e;
        }
    }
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
    printf("[ZORN27] launchd policy: rc=%d wdt=%d lite=%d bytes=%zu\n",
           error, disable_wdt, lite, strlen(gPolicyBuf));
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
        if (x16 == -47 && (uint32_t)ts.x[3] != 0) {
            ppid = resolve_send_peer(st, (uint32_t)ts.x[3], peer, sizeof(peer));
            if (ppid > 1 && ppid != pid && first_peer < 0) first_peer = ppid;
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
        printf("[ZORN27] %s.t%d x16=%lld x0=0x%llx x2=0x%llx x3=0x%llx peer=%d(%s) pc=0x%llx lr=0x%llx bt=%llx,%llx,%llx,%llx\n",
               tag, ti, (long long)x16,
               (unsigned long long)ts.x[0], (unsigned long long)ts.x[2], (unsigned long long)ts.x[3],
               (int)ppid, peer[0] ? peer : "-",
               (unsigned long long)strip_pac(ts.pc), (unsigned long long)strip_pac(ts.lr),
               (unsigned long long)bt[0], (unsigned long long)bt[1],
               (unsigned long long)bt[2], (unsigned long long)bt[3]);
        thread_deallocate(ths[ti]);
    }
    proc_rele(sp);
    return first_peer;
}

void zorn_proc_probe27(void)
{
    int total = 0;
    int sb = -1, bb = -1, setup = -1, lsd = -1, dm = -1, pb = -1, isa = -1;
    char name[32];
    for (int pid = 1; pid <= 512; ++pid) {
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
        proc_rele(p);
    }
    printf("[ZORN27] procs=%d SB=%d bb=%d Setup=%d lsd=%d dm=%d PB=%d icon=%d\n",
           total, sb, bb, setup, lsd, dm, pb, isa);
    dump_proc_detail("SB", sb);
    (void)dump_active_threads("SB", sb);
    dump_proc_detail("bb", bb);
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
