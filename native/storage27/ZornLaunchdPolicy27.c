// SPDX-License-Identifier: BSD-2-Clause-Patent
// Write launchd disabled.plist overrides on writable /private/var before /sbin/launchd starts.
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/proc.h>
#include <sys/sysproto.h>
#include <sys/fcntl.h>
#include <sys/stat.h>
#include <pexpert/pexpert.h>
#include <string.h>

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
    "com.apple.fairplayd.A2,com.apple.passd,com.apple.mobile.obliteration,com.apple.coreduetd,"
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
