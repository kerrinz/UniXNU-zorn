#!/usr/bin/env python3
"""Compile and link the scoped sheng stock app view with the archived K80 recipes."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
RELEASE = runpy.run_path(str(REPO/'scripts/build-ios26-release.py'))


def pin(path):
    with path.open('rb') as stream:
        return dict(path=str(path), sha256=hashlib.file_digest(stream, 'sha256').hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    baseline = parser.add_mutually_exclusive_group(required=True)
    baseline.add_argument('--isolated-build', type=Path)
    baseline.add_argument('--persistent-build', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--trace-enumeration', action='store_true',
                        help='Passively report native /Applications enumeration via existing CDC')
    args = parser.parse_args()
    persistent = args.persistent_build is not None
    prior = (args.persistent_build or args.isolated_build).resolve(strict=True)
    out = args.out.resolve()
    record = json.loads((prior/'offline.json').read_text())
    kernel = Path(record['kernel']['path'])
    if (record['persistent_mount'] != persistent or bool(record.get('isolated_migration')) == persistent
            or pin(kernel) != record['kernel']):
        raise ValueError('Expected the exact linked K80 baseline for the selected Data mode')
    overlay = Path(record['root_overlay']['path'])
    if pin(overlay) != {key: record['root_overlay'][key] for key in ('path', 'sha256')}:
        raise ValueError('The archived root overlay differs')
    ref = json.loads(overlay.read_text())['composition']
    composition = Path(ref['path'])
    if pin(composition) != {key: ref[key] for key in ('path', 'sha256')}:
        raise ValueError('The archived root composition differs')
    root = json.loads(composition.read_text())
    mount_style = root.get('stock_app_mount_style', 'union')
    if mount_style not in ('union', 'per-app'):
        raise ValueError('Unexpected stock app mount style')
    command_file = prior/'link.command.json'
    link = json.loads(command_file.read_text())['arguments']
    index = link.index('-filelist') + 1
    listing = Path(link[index])
    entries = listing.read_text().splitlines()
    if Path(link[link.index('-o') + 1]) != kernel:
        raise ValueError('The archived link points at a different kernel')
    out.mkdir()
    objects = {}
    startup = out/'ZornStockAppView26.inc'
    shutil.copyfile(HERE/startup.name, startup)
    trace = None
    trace_sources = []
    if args.trace_enumeration:
        if not persistent or mount_style != 'union' or not record.get('stock_app_open_cadence'):
            raise ValueError('Directory observations require the persistent union CDC candidate')
        for name in ('trace-enumeration.py', 'ZornAppEnumeration26.inc'):
            shutil.copyfile(HERE/name, out/name)
            trace_sources.append(pin(out/name))
        trace = runpy.run_path(str(out/'trace-enumeration.py'))
    union_patches = []
    union_inputs = {}
    if mount_style == 'union':
        plan = json.loads(RELEASE['PROFILE'].read_text())
        expected = {
            'vfs_attrlist.o': ('450c4b2de9a7b0abd8babb6a31e1578bd7c68f51b87a88df22cf888809152b22',
                              '45d5a506f89f74fcce990391d551a3104d6afad0aa7963fe346a433584b94499'),
            'vfs_lookup.o': ('fedcd63bc45ce143dfb5f6ddd9cc71d1a2bd435a217fcf6b38feeabdef8d45c4',
                             'a9d204f79249c6a20bd3306cb49c87dcc20c57da96eba442e99a3646aa5171fd'),
        }
        sources = {'bsd/vfs/vfs_attrlist.c', 'bsd/vfs/vfs_lookup.c'}
        patches = [entry for entry in plan['kernel_patches'] if entry['source'] in sources]
        if len(patches) != len(sources) or {entry['source'] for entry in patches} != sources:
            raise ValueError('The release must select both union VFS fixes exactly once')
        for patch in patches:
            name = Path(patch['source']).with_suffix('.o').name
            original, = (Path(entry) for entry in entries if Path(entry).name == name)
            recipe_file = original.with_suffix('.o.json')
            if (pin(original)['sha256'], pin(recipe_file)['sha256']) != expected[name]:
                raise ValueError('The archived union VFS object or recipe changed')
            recipe, _ = json.JSONDecoder().raw_decode(recipe_file.read_text().lstrip())
            source = out/patch['source']
            source.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(recipe['file'], source)
            union_inputs[name] = source
        union_patches = RELEASE['apply_kernel_patches'](out, patches)

    extra = ('0468-vfs_syscalls.o',) if trace else ()
    for name in ('bind_vfsops.o', '0703-kern_exec.o', '1230-ZornUfsOwner26.cpo', *union_inputs, *extra):
        original, = (Path(entry) for entry in entries if Path(entry).name == name)
        if name in union_inputs:
            recipe_file = original.with_suffix('.o.json')
            recipe, _ = json.JSONDecoder().raw_decode(recipe_file.read_text().lstrip())
            original_source = Path(recipe['file'])
            source = union_inputs[name]
            cwd = recipe['directory']
            if trace and name == 'vfs_attrlist.o':
                source.write_text(trace['attrlist'](source.read_text(), out/'ZornAppEnumeration26.inc'))
        elif name == 'bind_vfsops.o':
            recipe_file = original.with_suffix('.o.json')
            recipe, _ = json.JSONDecoder().raw_decode(recipe_file.read_text().lstrip())
            original_source = Path(recipe['file'])
            source = out/'bsd/miscfs/bindfs/bind_vfsops.c'
            source.parent.mkdir(parents=True)
            shutil.copyfile(original_source, source)
            subprocess.run(['patch', '-p1', '-F', '0', '-i', HERE/'bindfs-vget.patch'],
                           cwd=out, check=True)
            if pin(source)['sha256'] != '1df1045bc4c9523d57658c9e67f1c630e43c5b490d4afad1e6d397c9baa099e8':
                raise ValueError('Unexpected bindfs vget input for the mount-root correction')
            subprocess.run(['git', 'apply', '--whitespace=error', HERE/'bindfs-root-vget.patch'],
                           cwd=out, check=True)
            if pin(source)['sha256'] != '15facf68f1ccdd98e08f202b510c5f81baf2c2544bc8754c9a1e29c4a57edfca':
                raise ValueError('The bindfs mount-root correction result differs')
            cwd = recipe['directory']
        elif name == '0703-kern_exec.o':
            recipe_file = original.with_suffix('.o.command.json')
            recipe = json.loads(recipe_file.read_text())
            original_source, = (Path(arg) for arg in recipe['arguments'] if arg.endswith('/kern_exec.c'))
            body = original_source.read_text()
            start = 'void\nload_init_program(proc_t p)\n{'
            ready = ('\t(void) mach_vm_allocate_kernel(map, &scratch_addr, map_page_size,\n'
                     '\t    VM_MAP_KERNEL_FLAGS_ANYWHERE());')
            if body.count(start) != 1 or body.count(ready) != 1:
                raise ValueError('The exact K80 PID 1 source anchors differ')
            source = out/'kern_exec.c'
            source.write_text(body.replace(start, f'#include "{startup}"\n\n{start}')
                .replace(ready, ready + '\n\tzorn_stock_app_view(p, (user_addr_t)scratch_addr);'))
            cwd = recipe['cwd']
        elif name == '0468-vfs_syscalls.o':
            recipe_file = Path(str(original) + '.command.json')
            recipe = json.loads(recipe_file.read_text())
            original_source, = (Path(arg) for arg in recipe['arguments'] if arg.endswith('/vfs_syscalls.c'))
            source = out/'vfs_syscalls.c'
            source.write_text(trace['syscalls'](original_source.read_text()))
            cwd = recipe['cwd']
        else:
            recipe_file = Path(str(original) + '.command.json')
            recipe = json.loads(recipe_file.read_text())
            original_source, = (Path(arg) for arg in recipe['arguments'] if arg.endswith('/ZornUfsOwner26.cpp'))
            body = original_source.read_text()
            declaration = 'static unsigned retainedCatalogueStage;'
            field = '    char thermal[26];'
            if body.count(declaration) != 1 or body.count(field) != 1:
                raise ValueError('The exact K80 CDC source anchors differ')
            source = out/'ZornUfsOwner26.cpp'
            body = body.replace(declaration, declaration + '''
extern "C" int zorn26_stock_app_view_result(void);
extern "C" int zorn26_stock_app_fileid_result(void);''').replace(field, '''    {
        char view[40];
        const int length = snprintf(view, sizeof(view), ",sv=%d,svi=%d",
            zorn26_stock_app_view_result(), zorn26_stock_app_fileid_result());
        if (length > 0 && unsigned(length) < sizeof(view))
            size = ZornQueueAdmission397::append(line, cap, size, view, unsigned(length));
    }
''' + field)
            if persistent and mount_style == 'per-app':
                cadence = '    if (idle && completed >= 16) return cadencePacket571(line, cap, completed);'
                if body.count(cadence) != 1:
                    raise ValueError('The persistent CDC handoff differs')
                body = body.replace(cadence, '''    if (idle && completed >= 16) {
        const unsigned bytes = cadencePacket571(line, cap, completed);
        if (bytes != ZORN_CDC_PENDING270) return bytes;
        return zorn_gpu_progress_next201(cookie, line, cap, completed);
    }''')
            if trace:
                body = trace['owner'](body)
            source.write_text(body)
            cwd = recipe['cwd']
        command = recipe['arguments']
        src_index = command.index(str(original_source))
        command[src_index] = str(source)
        command.extend(['-iquote', str(original_source.parent)])
        if name == '0703-kern_exec.o':
            if persistent:
                command.append('-DZORN_STOCK_APP_PERSISTENT_DATA=1')
            if mount_style == 'per-app':
                command.append('-DZORN_STOCK_APP_PER_BUNDLE=1')
        target = out/name
        RELEASE['new_output_paths'](command, target)
        RELEASE['checked'](command, cwd=cwd, log=target.with_suffix('.log'))
        objects[str(original)] = dict(stock=pin(original), source=pin(original_source),
            recipe=pin(recipe_file), patched_source=pin(source), candidate=pin(target), command=command, cwd=cwd)

    filelist = out/'link.filelist'
    filelist.write_text(''.join(objects[p]['candidate']['path'] + '\n' if p in objects else p + '\n'
                               for p in entries))
    link[index] = str(filelist)
    target = out/'kernel.macho'
    link[link.index('-o') + 1] = str(target)
    RELEASE['checked'](link, cwd=out, log=out/'link.log')
    if subprocess.check_output(['xcrun', 'nm', '-u', target]).strip():
        raise ValueError('The stock app view candidate has unresolved symbols')
    data = dict(status='full-link-only', device_ready=False, persistent_mount=persistent,
        stock_app_mount_style=mount_style, kernel=pin(target),
        base_link=pin(command_file), base_filelist=pin(listing), objects=objects,
        union_patches=union_patches,
        enumeration_observation=bool(trace), enumeration_sources=trace_sources,
        bindfs_patch=pin(HERE/'bindfs-vget.patch'), bindfs_root_patch=pin(HERE/'bindfs-root-vget.patch'),
        startup_source=pin(startup),
        filelist=pin(filelist), link=link)
    receipt = out/'receipt.json'
    receipt.write_text(json.dumps(data, indent=2) + '\n')
    if root.get('stock_app_view'):
        if (bool(root.get('isolated_migration')) == persistent or not root['filesystem_verified']
                or root['root_installed']):
            raise ValueError('Expected the verified stock app root composition for the selected Data mode')
        replaced = {original: item['candidate'] for original, item in objects.items()}
        retained = [item for item in record['staged_objects'] if item['path'] not in replaced]
        package = dict(record, kernel=data['kernel'], stock_app_view=pin(receipt),
                       staged_objects=retained + list(replaced.values()))
        (out/'offline.json').write_text(json.dumps(package, indent=2) + '\n')
    print(receipt)


if __name__ == '__main__':
    main()
