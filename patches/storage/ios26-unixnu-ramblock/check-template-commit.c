/* Run inside an empty directory on a disposable Darwin filesystem. The
 * freestanding PID 1 paths are rooted here; filesystem operations are real. */
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioccom.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/wait.h>
#include <unistd.h>

enum cut { none, after_create, partial, after_write, before_publish, after_publish, sync_failure };
static enum cut fault;
static const char *relative(const char *path)
{
    if (!strcmp(path, "/private/var")) return ".";
    assert(!strncmp(path, "/private/var/", 13));
    return path + 13;
}
static int test_open(const char *path, int flags, mode_t mode)
{
    int fd = open(relative(path), flags, mode);
    if (fd >= 0 && fault == after_create && (flags & O_CREAT)) _exit(75);
    return fd;
}
static int test_lstat(const char *path, struct stat *st)
{
    int result = lstat(relative(path), st);
    if (!result && st->st_uid == geteuid()) st->st_uid = st->st_gid = 0;
    return result;
}
static ssize_t test_write(int fd, const void *buf, size_t len)
{
    if (fault == partial) {
        assert(write(fd, buf, 5) == 5);
        _exit(75);
    }
    ssize_t count = write(fd, buf, len);
    if (fault == after_write && count == (ssize_t)len) _exit(75);
    return count;
}
static long test_syscall(long number, long a, long b, long c, long d, long e, long f)
{
    assert(f == 0);
    if (number == 242) {
        assert((unsigned long)b == _IOW('A', 1, uint32_t) && *(uint32_t *)c == 2 && !d && !e);
        if (fault == sync_failure) return -1;
        return fsctl(relative((const char *)a), b, (void *)c, 0);
    }
    assert(number == 488 && a == AT_FDCWD && c == AT_FDCWD && e == RENAME_EXCL);
    if (fault == before_publish) _exit(75);
    int result = renameatx_np(a, relative((const char *)b), c, relative((const char *)d), e);
    if (!result && fault == after_publish) _exit(75);
    return result;
}
#define lstat test_lstat
#define open test_open
#define write test_write
#define mini_syscall test_syscall
#include "ZornPersistentDataInit26.inc"
#undef write
#undef open
#undef lstat

static void create(const char *path, const char *contents)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(fd >= 0 && write(fd, contents, strlen(contents)) == (ssize_t)strlen(contents));
    assert(close(fd) == 0);
}
int main(int argc, char **argv)
{
    const char *pending = relative(data_stamp_pending);
    const char *final = relative(data_stamp);
    char template_value[] = "state from this boot";
    if (argc == 2 && !strcmp(argv[1], "interrupt")) {
        create("user-preference", template_value);
        fault = partial;
        (void)commit_persistent_template();
        return 1;
    }
    if (argc == 2 && !strcmp(argv[1], "resume")) {
        assert(access(final, F_OK) != 0 && errno == ENOENT);
        assert(persistent_template_status() == 1 && persistent_template_status() == 1);
        assert(access(pending, F_OK) != 0 && errno == ENOENT);
        char value[sizeof(template_value)] = {};
        int fd = open("user-preference", O_RDONLY);
        assert(fd >= 0 && read(fd, value, sizeof(value)) == (ssize_t)strlen(template_value));
        assert(!strcmp(value, template_value) && close(fd) == 0);
        puts("PASS resumed pending stamp and retained preference after remount");
        return 0;
    }
    assert(argc == 1);
    create("user-preference", template_value);
    for (enum cut point = none; point < sync_failure; ++point) {
        assert(persistent_template_status() == 0);
        pid_t pid = fork();
        assert(pid >= 0);
        if (!pid) {
            fault = point;
            if (!commit_persistent_template()) { perror("commit_persistent_template"); _exit(1); }
            _exit(0);
        }
        int status;
        assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
        assert(WEXITSTATUS(status) == (point == none ? 0 : 75));
        if (point > none && point < after_publish) assert(access(final, F_OK) != 0 && errno == ENOENT);
        assert(persistent_template_status() == 1 && persistent_template_status() == 1);
        assert(access(pending, F_OK) != 0 && errno == ENOENT);
        assert(unlink(final) == 0);
    }
    fault = sync_failure;
    assert(!commit_persistent_template() && persistent_template_status() == 0);
    fault = none;
    create(final, "unexpected");
    assert(!commit_persistent_template() && persistent_template_status() == -1);
    assert(unlink(final) == 0 && unlink(pending) == 0);
    create(pending, "wrong");
    assert(persistent_template_status() == -1 && unlink(pending) == 0);
    assert(symlink("user-preference", pending) == 0);
    assert(persistent_template_status() == -1 && unlink(pending) == 0);
    char actual[sizeof(template_value)] = {};
    int fd = open("user-preference", O_RDONLY);
    assert(fd >= 0 && read(fd, actual, sizeof(actual)) == (ssize_t)strlen(template_value));
    assert(!strcmp(actual, template_value) && close(fd) == 0);
    assert(unlink("user-preference") == 0);
    puts("PASS normal commit, five interruption points, volume error, existing final and invalid pending entries");
}
