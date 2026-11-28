// SPDX-License-Identifier: BSD-2-Clause-Patent
// Publish the preserved donor bundles before stock launchd starts its services.
#include <copyfile.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

static const char data[] = "/private/var";
static const char inbox[] = "/private/var/staged_system_apps";
static const char work[] = "/private/var/db/zorn-stock-app-staging";
#ifdef ZORN_STOCK_PAYLOAD_IN_REDWOOD
static const char source_root[] = "/redwood/stock-staging-payloads";
#else
static const char source_root[] = "/Applications";
#endif

static int ensure_directory(const char *path, mode_t mode, dev_t device)
{
    struct stat st;
    if (mkdir(path, mode) != 0 && errno != EEXIST)
        return -1;
    if (lstat(path, &st) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode) || st.st_dev != device || st.st_uid != 0 ||
        (st.st_mode & (S_IWGRP | S_IWOTH))) {
        errno = EPERM;
        return -1;
    }
    return 0;
}

static int publish(const char *name)
{
    char source[128], prepared[128], target[128], claim[128];
    snprintf(source, sizeof(source), "%s/%s", source_root, name);
    snprintf(prepared, sizeof(prepared), "%s/%s", work, name);
    snprintf(target, sizeof(target), "%s/%s", inbox, name);
    snprintf(claim, sizeof(claim), "%s/%s.attempt", work, name);

    struct stat st;
    if (lstat(target, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) {
            errno = EEXIST;
            return -1;
        }
        printf("existing %s\n", name);
        return 0;
    }
    if (errno != ENOENT || lstat(source, &st) != 0)
        return -1;
    if (!S_ISDIR(st.st_mode)) {
        errno = EINVAL;
        return -1;
    }

    int fd = open(claim, O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        if (errno != EEXIST)
            return -1;
        // A successful exclusive rename consumes the scratch path. A surviving
        // tree means the copy was never published; leave it intact for inspection.
        if (lstat(prepared, &st) == 0) {
            fprintf(stderr, "unpublished staging tree for %s\n", name);
            errno = EINPROGRESS;
            return -1;
        }
        if (errno != ENOENT)
            return -1;
        // A claim alone does not establish that the bundle was published.
        errno = EINPROGRESS;
        return -1;
    }
    // Leave the claimed scratch tree available if interrupted.
    int ok = fsync(fd) == 0;
    if (close(fd) != 0 || !ok)
        return -1;
    if (copyfile(source, prepared, NULL,
                 COPYFILE_ALL | COPYFILE_RECURSIVE | COPYFILE_EXCL | COPYFILE_NOFOLLOW) != 0)
        return -1;
    if (renamex_np(prepared, target, RENAME_EXCL) != 0)
        return -1;
    int directory = open(inbox, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (directory < 0)
        return -1;
    ok = fsync(directory) == 0;
    if (close(directory) != 0 || !ok)
        return -1;
    printf("published %s\n", name);
    return 0;
}

static int handoff_inbox(dev_t device)
{
    int directory = open(inbox, O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (directory < 0)
        return -1;
    struct stat st;
    int result = fstat(directory, &st);
    if (result == 0 && (!S_ISDIR(st.st_mode) || st.st_dev != device || st.st_uid != 0 ||
                       st.st_gid != 0 || (st.st_mode & 0777) != 0755)) {
        errno = EPERM;
        result = -1;
    }
    // installcoordinationd runs as mobile. Keep the private copy scratch root-owned.
    if (result == 0)
        result = fchown(directory, 501, 501);
    if (result == 0)
        result = fsync(directory);
    int saved = errno;
    if (close(directory) != 0 && result == 0)
        return -1;
    errno = saved;
    return result;
}

#ifdef ZORN_COORDINATOR_STDERR
// The job runs as mobile and cannot create a file in the root-owned db directory.
static int prepare_coordinator_log(dev_t device)
{
    const char directory[] = "/private/var/db";
    if (ensure_directory(directory, 0755, device) < 0)
        return -1;
    int parent = open(directory, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (parent < 0)
        return -1;
    int fd = openat(parent, "zorn-installcoordination.log",
                    O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC | O_WRONLY, 0600);
    int ok = fd >= 0 && fchown(fd, 501, 501) == 0 && fsync(fd) == 0;
    int error = ok ? 0 : errno;
    if (fd >= 0 && close(fd) < 0 && !error)
        error = errno;
    if (!error && fsync(parent) < 0)
        error = errno;
    if (close(parent) < 0 && !error)
        error = errno;
    errno = error;
    return error ? -1 : 0;
}
#endif

int main(void)
{
    struct statfs fs;
    struct stat st;
    int mode = 0;
#ifdef ZORN_ISOLATED_MIGRATION_DATA
    const int expected_mode = 3;
#else
    const int expected_mode = 2;
#endif
    size_t length = sizeof(mode);
    setvbuf(stdout, NULL, _IOLBF, 0);
    alarm(35);
    if (getuid() != 0 || geteuid() != 0 || getppid() != 1 ||
        sysctlbyname("kern.zorn26_data_mode", &mode, &length, NULL, 0) != 0 ||
        length != sizeof(mode) || mode != expected_mode ||
        statfs(data, &fs) != 0 || strcmp(fs.f_fstypename, "hfs") != 0 ||
        strcmp(fs.f_mntonname, data) != 0 || (fs.f_flags & MNT_RDONLY) ||
        (fs.f_fssubtype & 3) != 3 || lstat(data, &st) != 0) {
        fputs("selected iOS 26 HFSX Data is unavailable\n", stderr);
        return 1;
    }
#ifdef ZORN_COORDINATOR_STDERR
    if (prepare_coordinator_log(st.st_dev) < 0) {
        perror("prepare coordinator stderr");
        return 1;
    }
#endif
    // A previous run may already have transferred this directory to mobile.
    // Once handed off, the installer owns its contents, including removals.
    struct stat published;
    if (lstat(inbox, &published) == 0 && S_ISDIR(published.st_mode) &&
        published.st_dev == st.st_dev && published.st_uid == 501 && published.st_gid == 501 &&
        (published.st_mode & 0777) == 0755)
        return 0;
    if (ensure_directory("/private/var/db", 0755, st.st_dev) != 0 ||
        ensure_directory(inbox, 0755, st.st_dev) != 0 ||
        ensure_directory(work, 0700, st.st_dev) != 0) {
        perror("staging directories");
        return 1;
    }
    const char *apps[] = {"Calculator.app", "Weather.app"};
    int failed = 0;
    for (size_t n = 0; n < sizeof(apps) / sizeof(apps[0]); ++n) {
        if (publish(apps[n]) != 0) {
            perror(apps[n]);
            failed = 1;
        }
    }
    if (!failed && handoff_inbox(st.st_dev) != 0) {
        perror("staging inbox handoff to mobile");
        return 1;
    }
    return failed;
}
