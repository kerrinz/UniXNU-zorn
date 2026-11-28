#!/usr/bin/env python3
"""Prepare a single protected K80 RAM-only migration scope from the v583 runner."""

import argparse
from pathlib import Path
import re
import runpy
import tomllib

HERE = Path(__file__).resolve().parent
COMMON = runpy.run_path(str(HERE / 'prepare-writable-trial.py'))
read, digest, exact, replace = (COMMON[name] for name in ('read', 'digest', 'exact', 'replace'))
DECODER = HERE.parents[1] / 'ios26/userland/builtin-apps/check-migration-cdc.py'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--review', type=Path, required=True)
    parser.add_argument('--prior-scope', type=Path, required=True)
    args = parser.parse_args()
    review = args.review.resolve(strict=True)
    if review.name != 'package-review.json':
        raise ValueError('Expected the fixed package review name')
    previous = args.prior_scope.resolve(strict=True)
    prior_bundle = exact(previous/'bundle.json', COMMON['BUNDLE'])
    template = exact(previous/'start.py', COMMON['SOURCE'])
    report = read(review)
    tag = report['boot_tag']
    ramfs = report.get('ramfs_control') is True
    mode = 'ramfs_control' if ramfs else 'isolated_migration'
    isolated = not ramfs
    accepted_data_args = set() if ramfs else {'zorn26_migration_ram_data=1'}
    if (not re.fullmatch('[a-f0-9]{32}', tag) or tag.startswith('05efb37f43c5')
            or report['isolated_migration'] is not isolated or report['persistent_mount']
            or not report['root_read_only'] or not report['data_read_only']
            or not report['embedded_seed'] or report['device_ready'] or report['device_runs']
            or report['flash'] or report['layout_change']
            or (report['trial_seconds'], report['timeout_seconds'], report['retries']) != (300, 600, 0)):
        raise ValueError('Expected exact RAM-only migration with physical Data protected')
    menu = tomllib.loads(exact(Path(report['menu']['path']), report['menu']['sha256']).read_text())
    entry, = menu['entry']
    boot_args = set(entry['args'].split())
    if (entry['type'] != 'xnu' or 'initrd' in entry or menu['boot']['on_return'] != 'reset'
            or {flag for flag in boot_args if flag.partition('=')[0] in
                ('zorn26_migration_ram_data', 'zorn26_retained_data_ro', 'zorn26_data_write')}
                != accepted_data_args
            or not {'rd=md0', 'zorn26_trial_seconds=300', 'zorn_wdt=1',
                    'zorn26_prearmed_recovery=1'} <= boot_args):
        raise ValueError('The exact ram-only loader or watchdog policy differs')
    link = review.with_name('offline.json')
    built = read(link)
    if (built['isolated_migration'] is not isolated or built['persistent_mount'] is not ramfs or built['boot_tag'] != tag
            or built['kernel'] != report['kernel'] or built['root_overlay'] != report['root_overlay']
            or built['write_seed']['sha256'] != report['data_seed']['sha256']):
        raise ValueError('Isolated kernel, Data seed or root overlay differs')
    view = report.get('stock_app_view')
    if view != built.get('stock_app_view'):
        raise ValueError('The stock app view package and link records differ')
    if view:
        exact(Path(view['path']), view['sha256'])
    extra_pins = "pins['stock_app_view'] = recorded(report['stock_app_view'])\n    " if view else ''
    scope_name = 'ramfs-gpu-control' if ramfs else 'migration-ram'
    source = template.read_text()
    substitutions = {
        "TAG = '05efb37f43c5451c9575921fb3d9a669'": f'TAG = {tag!r}',
        "BOOT = '834cfe872dda5f4bf517cda6e93d6de65bd27969326cb62ed3199ca4733fadce'":
            f"BOOT = {report['boot']['sha256']!r}",
        "SCOPE = 'single-92988a43-ios26-v583-05efb37f43c5-quoted-personalities-recovery-5037'":
            f"SCOPE = 'single-92988a43-ios26-{tag[:12]}-{scope_name}-5037'",
        "REVIEW_SHA = 'fc2b750c0b522bd18062ee4480288bdf8808df9c49e6ca5404f90cbd5940126c'":
            f'REVIEW_SHA = {digest(review)!r}',
        'v583-protected-scope.pending': f'ios26-migration-{tag[:12]}.pending',
        'Exact v583 one-shot archive verified offline.': 'Exact read-only Data control archive verified offline.',
    }
    for old, new in substitutions.items():
        source = replace(source, old, new)
    # A disconnected device is a host-side failure before admission. Keep the
    # one-shot directory exclusive once a matching host transport is present.
    source = replace(source, '    host = host_owner()\n', '')
    source = replace(source, "def start(bundle, ready, idle):\n    archived = OUT/'trial'",
                     "def start(bundle, ready, idle):\n    host = host_owner()\n    archived = OUT/'trial'")
    start = source.index('    report = load(REVIEW)')
    end = source.index('    bundle = dict(POLICY', start)
    source = source[:start] + f"""    report = load(REVIEW)
    require(report['boot_tag'] == TAG and report['boot']['sha256'] == BOOT
            and report['root_image']['sha256'] == ROOT and report[{mode!r}] is True
            and report['data_read_only'] is True and report['root_read_only'] is True,
            'RAM-only package scope differs')
    prior = load(pin(Path({str(prior_bundle)!r}), {COMMON['BUNDLE']!r})['path'])['pins']
    excluded = {{'boot','kernel','FAT','FD','ADT','menu','data_seed','BootShim','entry',
                 'link_receipt','native_identity_header','native_log_dependencies','record_identity',
                 'preflight','standard_boot_control'}}
    pins = {{name: recorded(row) for name, row in prior.items() if name not in excluded}}
    for role in ('boot','kernel','FAT','FD','ADT','menu','data_seed','BootShim','root_overlay','packer','adt_tool'):
        pins[role] = recorded(report[role])
    {extra_pins}pins.update(link_receipt=pin(Path({str(link)!r}), {digest(link)!r}),
                migration_decoder=pin(Path({str(DECODER)!r}), {digest(DECODER)!r}))
    require(pins['loader']['sha256'] == report['verified_members']['EFI/UniXNU/Drivers/DarwinBoot26.efi']
            and pins['manager']['sha256'] == report['verified_members']['EFI/BOOT/BOOTAA64.EFI']
            and pins['retained_firmware_closure']['sha256'] == report['firmware']['sha256'],
            'Inherited EFI or retained firmware differs')
    identity = OUT/'record-id.json'
    save(identity, dict(run_id=TAG, kernel_sha256=pins['kernel']['sha256'], boot_sha256=BOOT), True)
    pins.update(preflight=reviewed, record_identity=pin(identity), entry=pin(Path(__file__)))
""" + source[end:]
    out = review.parent/('observation-' + scope_name)
    compile(source, str(out/'start.py'), 'exec')
    out.mkdir()
    (out/'start.py').write_text(source)
    print(out/'start.py')


if __name__ == '__main__':
    main()
