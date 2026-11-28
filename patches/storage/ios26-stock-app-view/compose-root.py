#!/usr/bin/env python3
"""Move original app bundles to the read-only bindfs source in a local root clone."""

import argparse
import json
from pathlib import Path
import runpy
import subprocess

PATCHES = Path(__file__).resolve().parents[2]
CONTROL = runpy.run_path(str(PATCHES/'ios26/userland/builtin-apps/compose-placeholder-control.py'))
APPS = CONTROL['APPS']
PLACEHOLDERS = CONTROL['PLACEHOLDERS']
ARCHIVE = 'redwood/stock-staging-payloads'
EXPERIMENTS = (
    'redwood/sbin/zorn-stage-stock-apps',
    'usr/libexec/zorn-app-check',
    'System/Library/LaunchDaemons/org.unixnu.zorn.stock-migration.plist',
)
PID1 = 'redwood/sbin/init'
pin = CONTROL['pin']
mount_readonly = CONTROL['MOUNTS']['donor_image']


def require_absent(root, paths):
    for name in paths:
        path = root / name
        if path.exists() or path.is_symlink():
            raise ValueError(f'Unexpected existing path: {name}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--persistent-root', type=Path, required=True)
    init_mode = parser.add_mutually_exclusive_group()
    init_mode.add_argument('--isolated-init', type=Path,
                        help='reuse the archived RAM-only Data init for a hardware candidate')
    init_mode.add_argument('--persistent-init', type=Path,
                          help='use the persistent Data init with the original user-session boot task')
    parser.add_argument('--per-app', action='store_true',
                        help='keep the Applications directory on HFSX and bind only the selected bundles')
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    base = json.loads(args.persistent_root.read_text())
    root = Path(base['candidate']['path'])
    if not base['filesystem_verified'] or pin(root) != base['candidate'] or root.stat().st_mode & 0o222:
        raise ValueError('Expected the exact immutable persistent Data root')

    out = args.out.resolve()
    out.mkdir()
    init_receipt = args.isolated_init or args.persistent_init
    replacement = None
    if init_receipt:
        replacement = json.loads(init_receipt.read_text())
        init = Path(replacement['init']['path'])
        if (replacement.get('isolated_migration', False) != bool(args.isolated_init)
                or pin(init)['sha256'] != replacement['init']['sha256']):
            raise ValueError('PID 1 identity or Data mount mode differs from the selected receipt')
        if args.persistent_init:
            for role in ('stock_persona_init', 'candidate_source', 'mount_source'):
                member = replacement.get(role)
                if not member or pin(Path(member['path']))['sha256'] != member['sha256']:
                    raise ValueError('Persistent session boot source is missing or changed: ' + role)
            if replacement.get('persona_volume_dir'):
                member = replacement['persona_volume_dir']
                if pin(Path(member['path']))['sha256'] != member['sha256']:
                    raise ValueError('Persona volume directory source changed')
        subprocess.run(['/usr/bin/codesign', '--verify', '--strict', init], check=True)
    protected = dict(base['boot_support'])
    protected[PID1] = base['init']['sha256']
    preferences = 'Applications/Preferences.app/Info.plist'
    launchd_cache = 'System/Library/xpc/launchd.plist'
    with mount_readonly(root, out/'source-ro') as mount:
        require_absent(mount, (*EXPERIMENTS, ARCHIVE))
        apps = CONTROL['inspect'](mount, PLACEHOLDERS)
        protected[preferences] = pin(mount/preferences)['sha256']
        if args.persistent_init:
            for name in ('sbin/launchd.ios', 'usr/libexec/usermanagerd',
                         'System/Library/Extensions/NativeAdrenoMetal.clients'):
                path = mount/name
                if path.resolve(strict=True) != path or not path.is_file():
                    raise ValueError('Unexpected session boot input: ' + name)
                protected[name] = pin(path)['sha256']
        if (mount/launchd_cache).exists():
            protected[launchd_cache] = pin(mount/launchd_cache)['sha256']
    forbidden = EXPERIMENTS if launchd_cache in protected else (*EXPERIMENTS, launchd_cache)

    target = out/'ios26-root-stock-app-view.hfsx'
    subprocess.run(['/bin/cp', '-c', root, target], check=True)
    if root.samefile(target) or target.stat().st_size != root.stat().st_size:
        raise ValueError('Expected an independent offline root clone')
    target.chmod(0o600)
    with CONTROL['writable_clone'](target, out/'writable-clone') as mount:
        archive = mount/ARCHIVE
        if archive.resolve() != archive:
            raise ValueError('Unexpected symlink at the bindfs source')
        archive.mkdir(mode=0o755)
        for name in APPS:
            app = mount/'Applications'/name
            app.rename(archive/name)
            if args.per_app:
                app.mkdir(mode=0o755)
        if replacement:
            installed_init = mount/PID1
            if installed_init.resolve() != installed_init or pin(installed_init)['sha256'] != protected[PID1]:
                raise ValueError('The input PID 1 differs from the persistent Data baseline')
            installed_init.write_bytes(init.read_bytes())
            protected[PID1] = replacement['init']['sha256']
    target.chmod(0o400)

    with mount_readonly(target, out/'candidate-ro') as mount:
        require_absent(mount, forbidden)
        for name in APPS:
            app = mount/'Applications'/name
            if args.per_app:
                if app.resolve() != app or not app.is_dir() or any(app.iterdir()):
                    raise ValueError(f'Expected an empty ordinary app mount point: {name}')
            else:
                require_absent(mount, (f'Applications/{name}',))
        if CONTROL['inspect'](mount, PLACEHOLDERS, ARCHIVE) != apps:
            raise ValueError('Original app payloads, ownership or file IDs changed')
        if any(pin(mount/name)['sha256'] != digest for name, digest in protected.items()):
            raise ValueError('Protected launch or boot files changed')
        if replacement:
            subprocess.run(['/usr/bin/codesign', '--verify', '--strict', mount/PID1], check=True)
        subprocess.run(['/usr/sbin/diskutil', 'verifyVolume', mount], check=True, timeout=120)

    if pin(root) != base['candidate']:
        raise ValueError('The source root changed')
    receipt = dict(passed=True, filesystem_verified=True, root_installed=False,
                   source=base['candidate'], donor=base['donor'], candidate=pin(target),
                   stock_app_view=True, bindfs_source='/' + ARCHIVE, stock_apps=apps,
                   stock_app_mount_style='per-app' if args.per_app else 'union',
                   preserved=protected, isolated_migration=bool(args.isolated_init),
                   isolated_pid1=pin(args.isolated_init) if args.isolated_init else None,
                   persistent_pid1=pin(args.persistent_init) if args.persistent_init else None,
                   stock_persona_init=replacement.get('stock_persona_init') if args.persistent_init else None)
    (out/'compose-receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')


if __name__ == '__main__':
    main()
