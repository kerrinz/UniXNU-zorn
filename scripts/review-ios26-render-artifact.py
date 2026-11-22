#!/usr/bin/env python3
"""Bind an offline K80 rendering candidate to its release and retained root."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy
import subprocess
import tomllib


SCRIPTS = Path(__file__).resolve().parent
REPO = SCRIPTS.parent
WORKSPACE = REPO.parent
STATE_KEYS = ('stop_device_operations', 'stop_device_reason', 'active_run', 'runner_session')
PROFILE = 'ios-26.6.2-23G90'
ROLES = {
    'EFI/BOOT/BOOTAA64.EFI': 'manager',
    'EFI/UniXNU/Drivers/DarwinBoot26.efi': 'loader',
    'EFI/UniXNU/Payloads/kernel.macho': 'kernel',
    'EFI/UniXNU/Payloads/kernel.macho.adt': 'ADT',
    'EFI/UniXNU/unixnu.toml': 'menu',
}


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def load(path):
    return json.loads(Path(path).read_text())


def pin(path, exact=None):
    path = Path(path)
    require(not path.is_symlink() and path.is_file(), f'Regular artifact required: {path}')
    with path.open('rb') as fd:
        digest = hashlib.file_digest(fd, 'sha256').hexdigest()
    if exact is not None:
        require(digest == exact, f'Artifact digest differs: {path}')
    return dict(path=str(path.resolve()), bytes=path.stat().st_size, sha256=digest)


def pinned(row):
    result = pin(row['path'], row['sha256'])
    require(result['bytes'] == row.get('bytes', result['bytes']), f'Artifact size differs: {row["path"]}')
    return result


def contents(pins, role, row):
    pins[role] = pinned(row)
    return load(pins[role]['path'])


def object_sources(ledger, basename, names):
    found, = [Path(p) for p in ledger if re.fullmatch(r'\d+-'+basename+r'\.cpo', Path(p).name)]
    dependencies = found.with_suffix('.d')
    matched = {Path(path).name: Path(path) for path in dependencies.read_text().split()
               if Path(path).name in names}
    require(set(matched) == set(names), f'Missing compiled dependency for {basename}')
    return dict(object=pin(found, ledger[str(found)]), dependencies=pin(dependencies),
                recipe=pin(found.with_name(found.name+'.command.json')),
                sources={name: pin(path) for name, path in matched.items()})


def check_package(evidence, retained, pins):
    release = contents(pins, 'release_manifest', evidence['package_manifest'])
    payload = contents(pins, 'payload_metadata', evidence['exact_FAT_and_boot_inputs'])
    receipt = contents(pins, 'link_receipt', evidence['link_receipt'])
    inputs = contents(pins, 'source_binding', evidence['source_binding'])
    verified = contents(pins, 'release_verify', evidence['verify_result'])
    require(evidence['profile'] == PROFILE and release['os_profile'] == PROFILE and release['device'] == 'zorn'
            and release['configuration'] == 'zorn_ios26_defconfig' and evidence['device_ready'] is False,
            'Unexpected release profile or artifact status')
    require(re.fullmatch('[0-9a-f]{32}', evidence['boot_tag']) and
            evidence['boot_tag'] == inputs['boot_tag'] == verified['boot_tag']
            and evidence['live_te'] == inputs['live_te'] and type(evidence['live_te']) is int
            and evidence['live_te'] in (1, 2), 'Boot or cadence identity differs')
    recipe = Path(inputs['live_te_compile_recipe'])
    pins['cadence_recipe'] = pin(recipe)
    command = 'ZORN_SCANOUT_TEST_TE='+str(evidence['live_te'])
    require('-D'+command in load(recipe)['arguments'], 'Native cadence compiler flag differs')
    for role in ('boot','kernel'):
        pins[role] = pinned(evidence[role])
    release_dir = Path(pins['release_manifest']['path']).parent
    pins['FAT'] = pin(release_dir/'payload/payload.img', release['outputs']['payload.img']['sha256'])
    for role in ('boot', 'kernel', 'FAT'):
        file = pins[role]
        expected = release['outputs'][Path(file['path']).name]
        require(all(expected[k] == file[k] for k in ('bytes', 'sha256')), f'Release {role} differs')
    require(Path(pins['kernel']['path']) == release_dir/'kernel/kernel.macho'
            and Path(pins['boot']['path']) == release_dir/'boot/boot.img'
            and receipt['kernel_sha256'] == pins['kernel']['sha256'] == verified['kernel_sha256']
            and payload['native_inputs_sha256'] == pins['link_receipt']['sha256']
            and receipt['inputs_sha256'] == pins['source_binding']['sha256']
            and verified['package_sha256'] == pins['release_manifest']['sha256']
            and receipt['cpu_page_bytes'] == 16384 and receipt['undefined_symbols'] == 0,
            'Native release binding differs')
    expected_args = retained['boot_args'].split(' ')
    expected_args.remove('zorn26_gpu_provider_claim=1')
    args = ' '.join(expected_args)
    require(payload['kernel_args'] == args == release['kernel_command_line']
            and len(args.encode('ascii')) == release['kernel_command_line_bytes'] < 1000
            and {'zorn_wdt=1','zorn26_gpu_cdc=1','zorn26_root=1'} <= set(expected_args),
            'Effective watchdog, serial or root argument differs')
    require(set(payload['members']) == set(ROLES)
            and payload['members']['EFI/UniXNU/Payloads/kernel.macho'] == pins['kernel']['sha256'],
            'FAT member closure differs')
    readback_pin, = [entry for entry in evidence['host_checks']
                     if Path(entry['path']).name == 'package-readback.json']
    readback = contents(pins, 'independent_packaging_readback', readback_pin)
    require(readback['passed'] is True and readback['primary_and_backup_markers'] is True
            and readback['boot_sha256'] == pins['boot']['sha256'] and readback['fat_sha256'] == pins['FAT']['sha256']
            and readback['fd_sha256'] == payload['fd_sha256'] and readback['root_sha256'] == payload['root_sha256']
            and readback['verified_members'] == payload['members'], 'Independent boot readback differs')
    pins['FD'] = pin(retained['pins']['FD']['archive'], payload['fd_sha256'])
    require(pins['FD']['sha256'] == retained['pins']['FD']['sha256'], 'Inherited FD differs')
    old_members = {row['FAT_path']:row for row in retained['FAT_members']}
    for name, role in ROLES.items():
        if role in ('kernel','menu'):
            continue
        pins[role] = pin(old_members[name]['readback'], payload['members'][name])
    menu = subprocess.check_output(['mcopy', '-i', pins['FAT']['path'], '::/EFI/UniXNU/unixnu.toml', '-'])
    require(hashlib.sha256(menu).hexdigest() == payload['members']['EFI/UniXNU/unixnu.toml']
            and tomllib.loads(menu.decode())['entry'][0]['args'] == args, 'Actual FAT menu differs')
    return payload, receipt, menu


def review(evidence_path, retained_path, bundle_path, root_proof_path):
    pins = {'candidate_record':pin(evidence_path), 'retained_record':pin(retained_path),
            'historical_bundle':pin(bundle_path), 'root_rehash':pin(root_proof_path)}
    evidence, history, bundle, proof = map(load, (evidence_path, retained_path, bundle_path, root_proof_path))
    retained = contents(pins, 'retained_package', history['exact_package'])
    require(retained['version'] == 371 and retained['runtime_roots_read_only'] is True
            and (retained['watchdog_seconds'], retained['recovery_timeout_seconds'], retained['retries']) == (300,600,0)
            and retained['synthetic_input_enabled'] is False, 'Retained protection policy differs')
    payload, receipt, menu = check_package(evidence, retained, pins)
    require(payload['parent_manifest_sha256'] == pins['retained_package']['sha256'], 'Retained package pin differs')

    root = evidence['root_image_bound_by_parent']
    path = Path(root['image'])
    require(root == retained['root'] and path.resolve() == Path(proof['path']) and not path.is_symlink()
            and path.is_file() and root['bytes'] == proof['bytes'] == path.stat().st_size
            and root['sha256'] == proof['sha256'] == payload['root_sha256']
            and proof['read_only'] is True and not path.stat().st_mode & 0o222, 'Retained root proof differs')
    old_pins = bundle['pins']
    with path.open('rb') as fd:
        first_page = hashlib.sha256(fd.read(4096)).hexdigest()
    require(first_page == proof['first_page_sha256'] == old_pins['root_first_page']['sha256'],
            'Retained root first page differs')
    old_roles = ('primary_GPT','backup_GPT','root_manifest','root_first_page',
                 'root_before','root_after','Data_header','Data_metadata','root_install_receipt')
    for role in old_roles:
        pins['historical_'+role] = pin(old_pins[role]['archive'], old_pins[role]['sha256'])
    install = load(pins['historical_root_install_receipt']['path'])
    require(install['expected_image_sha256'] == root['sha256'] and install['installed'] is True and
            install['protected_metadata_and_fences_unchanged'] is True, 'Historical installed root binding differs')

    ledger = receipt['link_objects']
    require(len(ledger) == receipt['objects'] == 1400, 'Native link input count differs')
    root_binding = object_sources(ledger, 'ZornRootPlatform26', ('ZornRootWindow26.h',))
    effective = contents(pins, 'retained_header_review', retained['effective_header_review'])
    prior, = [row for row in effective['header_checks'] if Path(row['resolved']).name == 'ZornRootWindow26.h']
    root_header = root_binding['sources']['ZornRootWindow26.h']
    require(root_header['sha256'] == prior['sha256'], 'Compiled root mapping differs from retained geometry')
    storage = REPO/'storage/unixnu64.json'
    require(storage.read_bytes() == (WORKSPACE/'uefi-zorn/payload/storage/unixnu64.json').read_bytes(),
            'Board and UEFI storage descriptors disagree')
    pins['storage_descriptor'] = pin(storage)
    storage_geometry = runpy.run_path(str(SCRIPTS/'prepare-ios26-physical-review.py'))['storage_geometry']
    layout = storage_geometry(Path(root_header['path']).read_text(), load(storage), root)

    retained_firmware = contents(pins, 'retained_firmware_closure', retained['firmware_input_closure'])
    firmware = object_sources(ledger, 'ZornGen7FirmwareAssets26', ('HoujiGmuFirmwareImage.h','HoujiCpFirmwareImages.h'))
    for row in retained_firmware['generated_K80_firmware_headers']:
        header = firmware['sources'][Path(row['path']).name]
        require(header['sha256'] == row['sha256'], 'Linked K80 firmware input differs')
    zap = object_sources(ledger, 'ZornGen7ZapOwner26', ('GpuZapAssets.h',))
    state = load(WORKSPACE/'out/zorn/unattended-active/current.json')
    return dict(status='offline-artifact-review', version=evidence['version'],
                boot_tag=evidence['boot_tag'], live_te=evidence['live_te'], inputs=pins,
                reviewed_MENU=dict(member='EFI/UniXNU/unixnu.toml', bytes=len(menu),
                                   sha256=payload['members']['EFI/UniXNU/unixnu.toml']),
                root_layout=layout, root_image=dict(root, supplied_full_hash_receipt_verified=True,
                                                     first_page_rechecked=True),
                native=dict(root=root_binding, GMU_and_CP=firmware, ZAP=zap),
                deferred_device_checks=['Fresh Recovery identity and selected host transport',
                    'Both GPT copies, installed root and Data protection windows, full BCB page and tail',
                    'GMU/HFI, known GPU result, Metal presentation and return to Recovery for this boot'],
                evidence_window=dict(live_scanout_us=500000, fixed_comparison_us=250000, attempts_limit=32,
                    log_absolute_lba=layout['native_log']['absolute_lba'], log_blocks=1,
                    expected_cdc_field='ds381', requires_human_input=False),
                trial_limits=dict(watchdog_seconds=300, host_recovery_timeout_seconds=600, attempts=1, retries=0),
                persisted_state={k:state.get(k) for k in STATE_KEYS},
                phone_access=False, allow_boot=False, ready=False, scope_created=False, claim_created=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('candidate-evidence','retained-evidence','historical-bundle','root-proof'):
        parser.add_argument('--'+arg, type=Path, required=True)
    args = parser.parse_args()
    try:
        result = review(args.candidate_evidence, args.retained_evidence, args.historical_bundle, args.root_proof)
    except (KeyError, TypeError, ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
