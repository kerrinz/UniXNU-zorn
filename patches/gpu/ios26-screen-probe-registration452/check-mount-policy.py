#!/usr/bin/env python3
"""Run the exact launcher mount-admission function against synthetic mount tables."""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

HARNESS = r'''
#include <cassert>
#include <cstring>
#include <initializer_list>
#include <sys/mount.h>
namespace {
struct statfs root{}, var{}, lsd{}, mobile{}, mounts[3]{};
int mountCount = 3;
int statfsMock(const char *path, struct statfs *out)
{
    if (!std::strcmp(path, "/")) *out = root;
    else if (!std::strcmp(path, "/private/var")) *out = var;
    else if (!std::strcmp(path, "/private/var/db/lsd")) *out = lsd;
    else if (!std::strcmp(path, "/private/var/mobile/Library/Caches")) *out = mobile;
    else return -1;
    return 0;
}
int mountsMock(struct statfs **out, int mode)
{
    assert(mode == MNT_NOWAIT);
    *out = mounts;
    return mountCount;
}
}
'''
CHECKS = r'''
int main()
{
    root.f_flags = MNT_RDONLY;
    std::strcpy(var.f_fstypename, "ramfs");
    std::strcpy(var.f_mntonname, "/private/var");
    std::memset(&var.f_fsid, 5, sizeof(var.f_fsid));
    lsd = mobile = var;
    mounts[0] = root;
    mounts[1] = var;
    std::strcpy(mounts[2].f_fstypename, "devfs");
    assert(volatileAppRegistry());

    root.f_flags = 0;
    assert(!volatileAppRegistry());
    root.f_flags = MNT_RDONLY;
    std::strcpy(var.f_fstypename, "apfs");
    assert(!volatileAppRegistry());
    std::strcpy(var.f_fstypename, "ramfs");
    var.f_flags = MNT_RDONLY;
    assert(!volatileAppRegistry());
    var.f_flags = 0;
    std::strcpy(var.f_mntonname, "/");
    assert(!volatileAppRegistry());
    std::strcpy(var.f_mntonname, "/private/var");
    std::memset(&lsd.f_fsid, 6, sizeof(lsd.f_fsid));
    assert(!volatileAppRegistry());
    lsd = var;
    std::strcpy(mounts[2].f_fstypename, "hfs");
    assert(!volatileAppRegistry());
    std::strcpy(mounts[2].f_fstypename, "devfs");
    mountCount = 0;
    assert(!volatileAppRegistry());
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('launcher', type=Path)
    args = parser.parse_args()
    source = args.launcher.read_text()
    begin = source.index('bool volatileAppRegistry()')
    end = source.index('bool bundleOnReadOnlyRoot()', begin)
    body = source[begin:end].replace('statfs(', 'statfsMock(').replace('getmntinfo(', 'mountsMock(')
    with tempfile.TemporaryDirectory(prefix='zorn452-registry-') as temp:
        file = Path(temp) / 'check.cpp'
        binary = file.with_suffix('')
        file.write_text(HARNESS + body + CHECKS)
        subprocess.run(['xcrun', 'clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        file, '-o', binary], check=True)
        subprocess.run([binary], check=True)
    print(json.dumps(dict(passed=True, mount_cases=8, persisted_registry_allowed=False)))


if __name__ == '__main__':
    main()
