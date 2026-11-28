#!/usr/bin/env python3
"""Prepare a fixed K80 persistent Data scope using the reviewed v583 Recovery runner."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy
import tomllib

HERE = Path(__file__).resolve().parent
SOURCE = '1623a2f50ea05fff80058e8d026491de61f6bf6fbfb9615ce2e75b3aed259534'
BUNDLE = '224ec43e21ba1c69a2dd5b78d916fc53aa16ff7217de5f18eb846efbc38cc789'
HELPER = HERE / 'persistent-data-recovery.py'
RECOVERY = runpy.run_path(str(HELPER))
SNAPSHOT = runpy.run_path(str(HERE / 'data_snapshot_format.py'))
BOOT_ARGUMENTS = runpy.run_path(str(HERE / 'builtin-bootargs.py'))
SHARED_DATA = runpy.run_path(str(HERE / 'shared-data-bootargs.py'))


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def exact(path, expected):
    if not path.is_file() or path.resolve() != path or digest(path) != expected:
        raise ValueError(f'Exact local input differs: {path}')
    return path


def read(path):
    return json.loads(path.read_text())


def replace(text, before, after):
    if text.count(before) != 1:
        raise ValueError(f'Reviewed runner anchor differs: {before}')
    return text.replace(before, after)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--review', type=Path, required=True)
    parser.add_argument('--link', type=Path, required=True)
    parser.add_argument('--header', type=Path, required=True)
    parser.add_argument('--prior-scope', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--resume', action='store_true', help='admit an already initialized seed, without a header write')
    parser.add_argument('--first-scope', type=Path)
    parser.add_argument('--first-snapshot', type=Path, help='verified template-proof.json from the first mount')
    parser.add_argument('--continuity-snapshot', type=Path,
                        help='verify all populated Data pages against this original Recovery snapshot before resuming')
    parser.add_argument('--converted-store', type=Path,
                        help='first APFS boot after conversion of the recovered HFSX snapshot; compare the installed store read-only')
    resets = parser.add_mutually_exclusive_group()
    resets.add_argument('--reset-empty-seed', action='store_true',
                        help='initialize from the pinned empty HFSX seed using the verified board PID 1 template')
    resets.add_argument('--reset-data', type=Path,
                        help='explicit authorized fresh-data.json; verify prior Data, then reset only its metadata')
    args = parser.parse_args()
    reset = args.reset_data is not None or args.reset_empty_seed
    if args.resume != bool(args.first_scope and args.first_snapshot) or bool(args.first_scope) != bool(args.first_snapshot):
        parser.error('Resume requires the exact first run and verified snapshot')
    if args.continuity_snapshot and not args.resume:
        parser.error('A continuity snapshot requires resume')
    if reset and not (args.resume and args.continuity_snapshot):
        parser.error('Reset requires the exact previous recovered run and complete Data snapshot')
    if args.converted_store and (not args.resume or not args.continuity_snapshot or reset):
        parser.error('First converted boot requires resume with an HFSX snapshot and cannot initialize or reset Data')
    review, link, header, previous, out = (
        path.resolve() for path in (args.review, args.link, args.header, args.prior_scope, args.out))
    previous_bundle = exact(previous / 'bundle.json', BUNDLE)
    previous_pins = read(previous_bundle)['pins']
    template = exact(previous / 'start.py', SOURCE)
    bare = read(review)
    kernel = exact(Path(bare['kernel']['path']), bare['kernel']['sha256'])
    seed = exact(Path(bare['data_seed']['path']), bare['data_seed']['sha256'])
    for kind in ('boot', 'FAT', 'FD', 'ADT', 'menu', 'BootShim', 'firmware', 'root_overlay'):
        exact(Path(bare[kind]['path']), bare[kind]['sha256'])
    menu = tomllib.loads(Path(bare['menu']['path']).read_text())
    entry, = menu['entry']
    boot_args = set(entry['args'].split())
    tag = bare['boot_tag']
    receipt = read(link)
    expected_kernel = receipt['kernel']
    probe = bare.get('iris_board_probe')
    if probe:
        probe_path = exact(Path(probe['path']), probe['sha256'])
        resolve_inputs = runpy.run_path(str(HERE / 'pack-trial.py'))['iris_probe_inputs']
        probe_kernel, probe_adt = resolve_inputs(probe_path, review.parent)
        base_command = read(review.parent / 'link.command.json')['arguments']
        base_kernel = exact(Path(expected_kernel['path']), expected_kernel['sha256'])
        if (link != review.parent / 'offline.json' or base_command.count('-o') != 1
                or base_command[base_command.index('-o') + 1] != str(base_kernel)
                or digest(probe_adt) != bare['ADT']['sha256']):
            raise ValueError('Iris probe does not match the baseline link or packaged device tree')
        expected_kernel = dict(path=str(probe_kernel), sha256=digest(probe_kernel))
    binding = SNAPSHOT['apfs_identity'](receipt.get('retained_apfs'))
    if receipt.get('retained_apfs') != bare.get('retained_apfs'):
        raise ValueError('Retained APFS binding differs between kernel and package')
    if args.converted_store and (not binding or bare.get('backing_data_read_only') or bare.get('populated_migration_overlay')):
        raise ValueError('First converted boot requires the installed writable APFS store')
    migration = receipt.get('populated_migration_overlay')
    if migration != bare.get('populated_migration_overlay'):
        raise ValueError('Populated migration package differs from linked kernel')
    if migration:
        if not args.continuity_snapshot or not bare.get('backing_data_read_only'):
            raise ValueError('Populated migration needs read-only backing and prior Data continuity')
        replay = read(exact(Path(migration['path']), migration['sha256']))
        snapshot = read(args.continuity_snapshot)
        if replay['run'] != snapshot['run'] or replay['base_sha256'] != snapshot['image_sha256']:
            raise ValueError('Migration records target a different Recovery snapshot')
    app_open_trace = bare.get('stock_app_open_trace')
    if app_open_trace != receipt.get('stock_app_open_trace'):
        raise ValueError('Stock App open trace inputs differ between the package and link')
    signature_trace = bare.get('stock_app_signature_trace')
    if signature_trace != receipt.get('stock_app_signature_trace') or (signature_trace and not app_open_trace):
        raise ValueError('Stock App signature trace inputs differ between the package and link')
    persona_trace = bare.get('stock_persona_trace')
    if persona_trace != receipt.get('stock_persona_trace'):
        raise ValueError('Stock persona trace inputs differ between the package and link')
    keystore_trace = bare.get('stock_keystore_trace')
    if keystore_trace != receipt.get('stock_keystore_trace'):
        raise ValueError('Stock KeyStore trace inputs differ between the package and link')
    bootstrap_trace = bare.get('stock_persona_bootstrap_trace')
    if bootstrap_trace != receipt.get('stock_persona_bootstrap_trace'):
        raise ValueError('Stock persona bootstrap trace differs between package and link')
    qtb_provider = bare.get('k80_qtb_provider')
    if qtb_provider != receipt.get('k80_qtb_provider'):
        raise ValueError('K80 QTB provider source differs between the package and link')
    statfs_trace = bare.get('stock_session_statfs_trace')
    if statfs_trace != receipt.get('stock_session_statfs_trace'):
        raise ValueError('Stock session statfs trace inputs differ between the package and link')
    for key in ('native_boot_output_trace', 'native_fs_control_trace', 'startup_dim10'):
        if bare.get(key, []) != receipt.get(key, []):
            raise ValueError(f'{key} inputs differ between the package and link')
    stock_trust = bare.get('stock_trust_cache')
    trust_member = 'EFI/UniXNU/Payloads/kernel.macho.trustcache'
    if stock_trust or trust_member in bare['verified_members']:
        prep = HERE.parents[2] / 'scripts/prepare-zorn-trustcache.py'
        expected = runpy.run_path(str(prep))['IOS26_BUNDLE']
        if (not stock_trust or stock_trust['sha256'] != expected
                or bare['verified_members'].get(trust_member) != expected
                or not args.resume or not args.continuity_snapshot):
            raise ValueError('Stock 23G90 trust control requires exact cache and resumed Data')
        exact(Path(stock_trust['path']), expected)
    delay = bare.get('persistent_start_delay_ms', 0)
    gpu_wait = bare.get('persistent_start_gpu_ready_ms', 0)
    if (delay != receipt.get('persistent_start_delay_ms', 0)
            or gpu_wait != receipt.get('persistent_start_gpu_ready_ms', 0)
            or ((delay or gpu_wait) and (not args.resume or not args.continuity_snapshot))):
        raise ValueError('A startup wait trial requires exact previously initialized Data continuity')
    view = bare.get('stock_app_view')
    if view != receipt.get('stock_app_view') or (view and not args.continuity_snapshot):
        raise ValueError('A persistent stock app view requires link agreement and complete Data continuity')
    if view:
        exact(Path(view['path']), view['sha256'])
    root = bare['root_image']['sha256']
    if (not re.fullmatch(r'[0-9a-f]{32}', tag) or tag[:12] == '05efb37f43c5'
            or root != '951d3de636fb50a26886ac6b07e24db5bf3da6a0b58be2706542f28339fca301'
            or (bare['trial_seconds'], bare['timeout_seconds'], bare['retries']) != (300, 600, 0)
            or not (bare['persistent_mount'] and bare['root_read_only'] and bare['embedded_seed'])
            or bare['flash'] or bare['layout_change'] or bare['device_ready'] or bare['data_read_only']
            or bare['device_runs'] != 0 or menu['boot']['on_return'] != 'reset'
            or not {'zorn26_data_write=1', 'zorn26_trial_seconds=300', 'zorn_wdt=1',
                    'zorn26_prearmed_recovery=1'} <= boot_args
            or 'zorn26_retained_data_ro=1' in boot_args or 'initrd' in entry
            or receipt['boot_tag'] != tag or expected_kernel != bare['kernel']
            or receipt['root_overlay'] != bare['root_overlay'] or receipt['write_seed'] != bare['data_seed']):
        raise ValueError('Exact persistent Data kernel, menu, and one-shot policy required')

    packed = HERE.parents[3] / 'UniXNU/drivers/DarwinBoot/Test/packed_ramdisk.py'
    api = runpy.run_path(str(packed))
    data, _ = api['inspect'](seed)
    if not data['packed'] or data['bytes'] != 4 << 30:
        raise ValueError('Expected a 4 GiB DBRDISK1 source')
    RECOVERY['verify_header'](header.read_bytes(), data['sha256'])
    binary = kernel.read_bytes()
    verified_root_read_table = bare.get('verified_root_read_table')
    if verified_root_read_table != receipt.get('verified_root_read_table'):
        raise ValueError('Root read hash table differs between the package and link')
    if verified_root_read_table:
        table = exact(Path(verified_root_read_table['path']), verified_root_read_table['sha256'])
        if binary.count(table.read_bytes()) != 1:
            raise ValueError('Root read hash table absent from the kernel')
    verified_root_read_policy = bare.get('verified_root_read_policy')
    if verified_root_read_policy != receipt.get('verified_root_read_policy'):
        raise ValueError('Signed root read policy differs between the package and link')
    policy_evidence = {}
    apfs_cache = bare.get('apfs_root_cache')
    overlay = read(Path(bare['root_overlay']['path']))
    hfs_cache = bare.get('hfs_root_cache')
    if bool(binding) != bool(apfs_cache) or (hfs_cache and binding):
        raise ValueError('Stock cache evidence does not match the Data filesystem')
    normal_cache = apfs_cache or hfs_cache
    if normal_cache:
        if ((bare.get('stock_launchd_cache_development') and not hfs_cache) or not stock_trust
                or not bare.get('signed_native_root') or not verified_root_read_policy):
            raise ValueError('Normal Data startup requires the signed native root and stock cache')
        verify = runpy.run_path(str(HERE / 'pack-trial.py'))['verify_stock_root_cache']
        if verify(overlay, hfs_cache['pid1'] if hfs_cache else None) != normal_cache:
            raise ValueError('Data root or signed stock cache changed after packaging')
        member = normal_cache['composition']
        role = 'apfs_cache_composition' if apfs_cache else 'hfs_cache_composition'
        policy_evidence[role] = (member['path'], member['sha256'])
        if hfs_cache:
            member = hfs_cache['pid1']
            policy_evidence['hfs_cache_pid1_receipt'] = (member['path'], member['sha256'])
    session_directories = bare.get('session_directories')
    if session_directories != receipt.get('session_directories'):
        raise ValueError('Session directory inputs differ between package and link')
    if session_directories:
        if (not args.resume or not args.continuity_snapshot or not bare.get('signed_native_root')
                or not (normal_cache or bare.get('stock_launchd_cache_development'))
                or bare.get('retired_empty_persona_template')):
            raise ValueError('Session directory preparation requires normal retained native Data')
        for role, member in session_directories.items():
            path = exact(Path(member['path']), member['sha256'])
            policy_evidence['session_directories_' + role] = (str(path), member['sha256'])
    shared_data = bare.get('shared_data_volume_control')
    SHARED_DATA['validate'](shared_data, entry['args'])
    if shared_data:
        if (not args.resume or not args.continuity_snapshot or not bare.get('signed_native_root')
                or not bare.get('stock_launchd_cache_development')
                or bare.get('retired_empty_persona_template')):
            raise ValueError('Shared-volume control requires normal retained native Data')
        for role in ('implementation', 'origin'):
            member = shared_data[role]
            path = exact(Path(member['path']), member['sha256'])
            policy_evidence['shared_data_args_' + role] = (str(path), member['sha256'])
    builtin_args = bare.get('builtin_root_args')
    if builtin_args != receipt.get('builtin_root_args'):
        raise ValueError('Built-in root arguments differ between package and link')
    if builtin_args:
        if not (normal_cache or bare.get('stock_launchd_cache_development')) or len(entry['args'].encode('ascii')) > 1000:
            raise ValueError('Built-in arguments require the bounded native-cache menu')
        BOOT_ARGUMENTS['validate'](builtin_args, binary, entry['args'])
        for role in ('source', 'patch', 'origin', 'implementation'):
            member = builtin_args[role]
            path = exact(Path(member['path']), member['sha256'])
            policy_evidence['builtin_root_args_' + role] = (str(path), member['sha256'])
    if verified_root_read_policy:
        proof = exact(Path(verified_root_read_policy['path']), verified_root_read_policy['sha256'])
        policy = read(proof)
        policy_evidence['verified_root_read_policy'] = (str(proof), verified_root_read_policy['sha256'])
        for name in ('manifest', 'anchor'):
            member = policy[name]
            path = exact(Path(member['path']), member['sha256'])
            if binary.count(path.read_bytes()) != 1:
                raise ValueError(f'Signed root read policy {name} absent from the kernel')
            policy_evidence['root_policy_' + name] = (str(path), member['sha256'])
    signed_native_root = bool(bare.get('signed_native_root'))
    if signed_native_root != bool(receipt.get('signed_native_root')):
        raise ValueError('Signed native root mode differs between the package and link')
    selector = bare.get('signed_root_selector')
    if selector != receipt.get('signed_root_selector'):
        raise ValueError('Signed native root selector differs between the package and link')
    if selector:
        path = exact(Path(selector['path']), selector['sha256'])
        policy_evidence['signed_root_selector'] = (str(path), selector['sha256'])
    if signed_native_root and (not verified_root_read_policy or 'rootdev=md0' not in boot_args
                               or any(arg.startswith('rd=') for arg in boot_args)):
        raise ValueError('Signed native root mode requires the exact rootdev and signature policy')
    cache_control = bare.get('stock_launchd_cache_development')
    cache_arguments = {arg for arg in boot_args if arg.partition('=')[0] == 'launchd_unsecure_cache'}
    if cache_arguments != ({'launchd_unsecure_cache=1'} if cache_control else set()):
        raise ValueError('Stock launchd cache policy differs from the package record')
    if cache_control:
        if (not signed_native_root or not verified_root_read_policy or not stock_trust
                or not args.resume or not args.continuity_snapshot
                or cache_control.get('runtime_amfi_cache_validation') is not False
                or cache_control.get('signed_root_reads') is not True
                or ('keepsyms=1' in boot_args) == bool(cache_control.get('omit_keepsyms'))):
            raise ValueError('Cache control requires signed root reads, retained Data and explicit diagnostic policy')
        for role in ('stock_cache', 'detached_signature', 'composition'):
            member = cache_control[role]
            if 'path' in member:
                path = exact(Path(member['path']), member['sha256'])
                policy_evidence['launchd_cache_' + role] = (str(path), member['sha256'])
            elif not hfs_cache:
                raise ValueError(f'Launchd cache {role} is missing path outside HFSX root')
    watchdog_policy = bare.get('stock_watchdog_policy')
    if watchdog_policy != receipt.get('stock_watchdog_policy'):
        raise ValueError('Stock watchdog policy differs between package and link')
    if watchdog_policy:
        if not cache_control or not args.resume or not args.continuity_snapshot:
            raise ValueError('Stock watchdog policy requires guarded native-cache resume')
        for role, member in watchdog_policy.items():
            path = exact(Path(member['path']), member['sha256'])
            policy_evidence['stock_watchdog_policy_' + role] = (str(path), member['sha256'])
        policy = read(Path(watchdog_policy['input']['path']))
        snapshot = read(args.continuity_snapshot)
        if policy['snapshot']['path'] != str(args.continuity_snapshot.resolve().with_name('template-proof.json')):
            raise ValueError('Stock watchdog policy belongs to another retained Data proof')
        proof = exact(Path(policy['snapshot']['path']), policy['snapshot']['sha256'])
        if read(proof)['image_sha256'] != snapshot['image_sha256']:
            raise ValueError('Stock watchdog policy belongs to another retained Data image')
        policy_evidence['stock_watchdog_policy_snapshot'] = (str(proof), policy['snapshot']['sha256'])
    persona_template = bare.get('retired_empty_persona_template')
    if persona_template != receipt.get('retired_empty_persona_template'):
        raise ValueError('Persona template comparison differs between package and link')
    if persona_template:
        if not cache_control or not args.resume or not args.continuity_snapshot:
            raise ValueError('Persona template comparison requires guarded native-cache resume')
        for role, member in persona_template.items():
            path = exact(Path(member['path']), member['sha256'])
            policy_evidence['persona_template_' + role] = (str(path), member['sha256'])
        policy = read(Path(persona_template['input']['path']))
        snapshot = read(args.continuity_snapshot)
        if policy['snapshot']['path'] != str(args.continuity_snapshot.resolve().with_name('template-proof.json')):
            raise ValueError('Persona template belongs to another retained Data proof')
        proof = exact(Path(policy['snapshot']['path']), policy['snapshot']['sha256'])
        if read(proof)['image_sha256'] != snapshot['image_sha256']:
            raise ValueError('Persona template belongs to another retained Data image')
        if policy['root_overlay_sha256'] != bare['root_overlay']['sha256']:
            raise ValueError('Persona template root may initialize the session before retirement')
        policy_evidence['persona_template_snapshot'] = (str(proof), policy['snapshot']['sha256'])
        member = policy['reference_source']
        path = exact(Path(member['path']), member['sha256'])
        policy_evidence['persona_template_reference'] = (str(path), member['sha256'])
    if cache_control and cache_control['composition'] != overlay['composition']:
        raise ValueError('Cache control does not belong to the embedded root overlay')
    patch = exact(Path(overlay['packed_pages']['path']), overlay['packed_pages']['sha256'])
    if (overlay['donor']['sha256'] != root or not overlay['source_verified']
            or binary.count(patch.read_bytes()) != 1 or binary.count(seed.read_bytes()) != 1
            or ('ZORN26' + tag[:12].upper()).encode() not in binary
            or bytes.fromhex(tag) not in binary):
        raise ValueError('Kernel root overlay, seed, or identity differs')

    scope_name = 'observation-reset' if reset else 'observation-resume' if args.resume else 'observation-initialize'
    if args.converted_store:
        scope_name = 'observation-converted'
    if out != review.parent / scope_name or review.name != 'package-review.json':
        raise ValueError('The fixed one-shot directory must be inside the exact candidate package')
    resume_evidence = {}
    if probe:
        resume_evidence['iris_board_probe'] = (str(probe_path), probe['sha256'])
    session_read = bare.get('session_read')
    if session_read != receipt.get('session_read'):
        raise ValueError('Session read probe differs between the package and link')
    if session_read:
        if not args.continuity_snapshot or reset or args.converted_store:
            raise ValueError('Session read requires the same recovered Data volume')
        for role, item in session_read.items():
            member = exact(Path(item['path']), item['sha256'])
            resume_evidence['session_read_' + role] = (str(member), item['sha256'])
        expected_read = read(Path(session_read['witness']['path']))
        if (expected_read['snapshot']['sha256'] != digest(args.continuity_snapshot)
                or expected_read['proof']['sha256'] != digest(args.first_snapshot)):
            raise ValueError('Preference witness belongs to a different Data snapshot')
    converted = None
    if args.resume:
        first = args.first_scope.resolve(strict=True)
        proof = args.first_snapshot.resolve(strict=True)
        run = first / 'trial/run.json'
        bundle = read(first / 'bundle.json')
        run_status, observed = read(run), read(proof)
        prior_binding = None if args.converted_store else binding
        same_seed = not (reset or args.converted_store)
        if (run_status['scope'] != bundle['scope'] or observed['run'] != bundle['scope']
                or not run_status['status'].startswith('recovered-')
                or run_status['boot_attempts'] != 1 or run_status['fastboot_returned_success'] is not True
                or observed['read_only_mount'] is not True
                or SNAPSHOT['apfs_identity'](observed.get('retained_apfs')) != prior_binding
                or (same_seed and bundle['pins']['data_seed']['sha256'] != bare['data_seed']['sha256'])
                or (same_seed and bundle['pins']['data_header26']['sha256'] != digest(header))
                or bundle['pins']['boot']['sha256'] == bare['boot']['sha256']):
            raise ValueError('Exact first hardware mount and Recovery snapshot required before resume')
        resume_evidence.update({role: (str(path), digest(path))
                                for role, path in (('first_run', run), ('first_data_snapshot', proof))})
        if args.continuity_snapshot:
            snapshot = args.continuity_snapshot.resolve(strict=True)
            captured = read(snapshot)
            if (captured['run'] != bundle['scope'] or captured['image_sha256'] != observed['image_sha256']
                    or captured['page_count'] != observed['overlay_pages']
                    or not 0 < captured['page_count'] <= RECOVERY['PAGES']
                    or captured['read_only_on_device'] is not True
                    or captured['proof_state'] != SNAPSHOT['snapshot_state'](prior_binding)
                    or SNAPSHOT['apfs_identity'](captured.get('retained_apfs')) != prior_binding):
                raise ValueError('Continuity snapshot does not match the verified prior Data volume')
            snapshot_role = 'conversion_source_snapshot' if args.converted_store else 'continuity_snapshot'
            resume_evidence[snapshot_role] = (str(snapshot), digest(snapshot))
        if args.converted_store:
            if (bundle['pins']['data_seed']['sha256'] == bare['data_seed']['sha256']
                    or bundle['pins']['data_header26']['sha256'] == digest(header)):
                raise ValueError('Converted Data must have a different seed and header from the HFSX installation')
            converted_api = runpy.run_path(str(HERE.parent / 'ios26-apfs-volume/converted_store.py'))
            store_path = args.converted_store.resolve(strict=True)
            converted = converted_api['converted_baseline'](store_path, snapshot, proof, binding, header.read_bytes(), seed, RECOVERY)
            resume_evidence['converted_store'] = (str(store_path), converted['store_sha256'])
            export_path = Path(converted['image']['path']).with_name('export.json')
            resume_evidence['converted_export'] = (str(export_path), converted['export_sha256'])
        if reset:
            exact(Path(captured['image']), captured['image_sha256'])
            if args.reset_empty_seed:
                empty = runpy.run_path(str(HERE / 'prepare-fresh-data.py'))['EMPTY_SHA']
                if (not hfs_cache or cache_control or migration or watchdog_policy or persona_template
                        or bare['data_seed']['sha256'] != empty
                        or bundle['pins']['data_seed']['sha256'] == empty):
                    raise ValueError('Empty reset requires the verified normal HFSX root, skipsetup template and original empty seed')
                member = hfs_cache['pid1']
                resume_evidence['empty_seed_pid1'] = (member['path'], member['sha256'])
            else:
                fresh_path = args.reset_data.resolve(strict=True)
                fresh = read(fresh_path)
                if (not fresh.get('verified') or fresh.get('fresh_data') is not True
                        or not cache_control
                        or fresh.get('prior_persona_records_copied') is not False
                        or fresh.get('skipsetup') is not True or fresh.get('phone_access') is not False
                        or fresh.get('seed_identity') != data['sha256'] or fresh.get('logical_bytes') != 4 << 30
                        or fresh['seed']['sha256'] != bare['data_seed']['sha256']
                        or fresh['header']['sha256'] != digest(header)
                        or fresh['source_composition'] != cache_control['composition']
                        or fresh.get('independent_recovery_watchdog_seconds') != 300
                        or migration or watchdog_policy or persona_template
                        or not signed_native_root or not stock_trust
                        or bundle['pins']['data_seed']['sha256'] == bare['data_seed']['sha256']):
                    raise ValueError('Explicit fresh seed proof is incompatible with this reset control')
                for role in ('seed', 'header', 'manifest'):
                    exact(Path(fresh[role]['path']), fresh[role]['sha256'])
                resume_evidence['fresh_data_reset'] = (str(fresh_path), digest(fresh_path))
            old = bundle['pins']['data_header26']
            old_header = exact(Path(old['archive']), old['sha256'])
            old_bytes = old_header.read_bytes()
            RECOVERY['verify_header'](old_bytes, old_bytes[24:56].hex())
            resume_evidence['pre_reset_header'] = (str(old_header), old['sha256'])
            resume_evidence['pre_reset_bundle'] = (str(first / 'bundle.json'), digest(first / 'bundle.json'))
    if migration:
        resume_evidence['populated_migration_replay'] = (migration['path'], migration['sha256'])
    if view:
        resume_evidence['stock_app_view'] = (view['path'], view['sha256'])
    if app_open_trace:
        trace_path = exact(Path(app_open_trace['path']), app_open_trace['sha256'])
        resume_evidence['stock_app_open_trace'] = (str(trace_path), app_open_trace['sha256'])
    if signature_trace:
        trace_path = exact(Path(signature_trace['path']), signature_trace['sha256'])
        resume_evidence['stock_app_signature_trace'] = (str(trace_path), signature_trace['sha256'])
    if persona_trace:
        trace_path = exact(Path(persona_trace['path']), persona_trace['sha256'])
        resume_evidence['stock_persona_trace'] = (str(trace_path), persona_trace['sha256'])
    if keystore_trace:
        trace_path = exact(Path(keystore_trace['path']), keystore_trace['sha256'])
        resume_evidence['stock_keystore_trace'] = (str(trace_path), keystore_trace['sha256'])
    if bootstrap_trace:
        bootstrap_path = exact(Path(bootstrap_trace['path']), bootstrap_trace['sha256'])
        resume_evidence['stock_persona_bootstrap_trace'] = (str(bootstrap_path), bootstrap_trace['sha256'])
    if qtb_provider:
        qtb_path = exact(Path(qtb_provider['path']), qtb_provider['sha256'])
        resume_evidence['k80_qtb_provider'] = (str(qtb_path), qtb_provider['sha256'])
    if statfs_trace:
        trace_path = exact(Path(statfs_trace['path']), statfs_trace['sha256'])
        resume_evidence['stock_session_statfs_trace'] = (str(trace_path), statfs_trace['sha256'])
    for key in ('native_boot_output_trace', 'native_fs_control_trace', 'startup_dim10'):
        for index, item in enumerate(bare.get(key, [])):
            trace_path = exact(Path(item['path']), item['sha256'])
            resume_evidence[f'{key}_{index}'] = (str(trace_path), item['sha256'])
    if verified_root_read_table:
        resume_evidence['verified_root_read_table'] = (str(table), verified_root_read_table['sha256'])
    resume_evidence.update(policy_evidence)
    if stock_trust:
        resume_evidence['stock_trust_cache'] = (stock_trust['path'], stock_trust['sha256'])
    out.mkdir()
    if converted:
        expected = out / 'converted-expected.json'
        expected.write_text(json.dumps(converted, indent=2) + '\n')
        resume_evidence['converted_data_expected'] = (str(expected), digest(expected))
    source = template.read_text()
    source = replace(source, "TAG = '05efb37f43c5451c9575921fb3d9a669'", f'TAG = {tag!r}')
    source = replace(source, "BOOT = '834cfe872dda5f4bf517cda6e93d6de65bd27969326cb62ed3199ca4733fadce'",
                     f"BOOT = {bare['boot']['sha256']!r}")
    source = replace(source, "SCOPE = 'single-92988a43-ios26-v583-05efb37f43c5-quoted-personalities-recovery-5037'",
                     f"SCOPE = 'single-92988a43-ios26-{tag[:12]}-persistent-data-5037'")
    source = replace(source, "REVIEW_SHA = 'fc2b750c0b522bd18062ee4480288bdf8808df9c49e6ca5404f90cbd5940126c'",
                     f'REVIEW_SHA = {digest(review)!r}')
    source = replace(source, 'data_read_only=True, layout_change=False, flash=False,',
                     'data_read_only=False, layout_change=False, flash=False,')
    start = source.index('    report = load(REVIEW)')
    stop = source.index('    bundle = dict(POLICY', start)
    source = source[:start] + f"""    report = load(REVIEW)
    prior = load(pin(Path({str(previous_bundle)!r}), {BUNDLE!r})['path'])['pins']
    excluded = {{'boot','kernel','FAT','FD','ADT','menu','data_seed','BootShim','entry',
                 'link_receipt','native_identity_header','native_log_dependencies','record_identity',
                 'preflight','standard_boot_control'}}
    pins = {{name: recorded(row) for name, row in prior.items() if name not in excluded}}
    for role in ('boot','kernel','FAT','FD','ADT','menu','data_seed','BootShim','root_overlay','packer','adt_tool'):
        pins[role] = recorded(report[role])
    pins.update(link_receipt=pin(Path({str(link)!r}), {digest(link)!r}),
                data_header26=pin(Path({str(header)!r}), {digest(header)!r}),
                data_helper=pin(Path({str(HELPER)!r}), {digest(HELPER)!r}))
    require(pins['loader']['sha256'] == report['verified_members']['EFI/UniXNU/Drivers/DarwinBoot26.efi']
            and pins['manager']['sha256'] == report['verified_members']['EFI/BOOT/BOOTAA64.EFI']
            and pins['retained_firmware_closure']['sha256'] == report['firmware']['sha256'],
            'Inherited EFI or retained firmware differs')
    for role, (path, digest) in {resume_evidence!r}.items():
        pins[role] = pin(Path(path), digest)
    identity = OUT/'record-id.json'
    save(identity, dict(run_id=TAG, kernel_sha256=pins['kernel']['sha256'], boot_sha256=BOOT), True)
    pins.update(preflight=reviewed, record_identity=pin(identity), entry=pin(Path(__file__)))
""" + source[stop:]
    source = replace(source, '        thermal_before(io)\n', '''        thermal_before(io)
        data_api = runpy.run_path(recorded(pins['data_helper'])['path'])
        data_api['ordered_window'](report)
''')
    source = replace(source, '            run(bundle, claim, record_result=record_result)', f'''            def validate_data_scope():
                state = load(CURRENT)
                require(state.get('active_admission') == str(OUT/'ready.json')
                        and not state.get('active_run') and not state.get('stop_device_operations'),
                        'Persistent Data admission changed')
                require_existing_adb(io)
                protected = protected_recovery(io, pins, bundle['accepted_recovery'])
                require(protected == windows and io.recovery_identity == report['recovery_identity'],
                        'Protected data or Recovery changed during Data admission')
                return protected

            io.deadline = time.monotonic() + 510
            header = Path(pins['data_header26']['archive'])
            if 'fresh_data_reset' in pins or 'empty_seed_pid1' in pins:
                expected_seed = {data['sha256']!r}
                if 'fresh_data_reset' in pins:
                    require(load(pins['fresh_data_reset']['archive'])['seed_identity'] == expected_seed,
                            'Fresh Data receipt differs from the embedded seed')
                try:
                    data_api['reset_data'](io, Path(pins['pre_reset_header']['archive']), header,
                        expected_seed, load(pins['continuity_snapshot']['archive']),
                        archived, validate_data_scope, save)
                except BaseException as error:
                    if (archived/'data-reset.claim.json').is_file():
                        stopped = load(CURRENT)
                        stopped.update(stop_device_operations=True, stop_device_reason=repr(error))
                        replace_state(stopped)
                    raise
            elif {args.resume!r}:
                validate_data_scope()
                require(io.read(data_api['DEVICE'], data_api['FIRST'], 1) == header.read_bytes(),
                        'Previously initialized Data header differs')
                if {bool(args.continuity_snapshot)!r}:
                    expected = load(pins[{'converted_data_expected' if args.converted_store else 'continuity_snapshot'!r}]['archive'])
                    if {bool(args.converted_store)!r}:
                        expected = expected['overlay']
                    fences = data_api['adjacent'](io)
                    observed = data_api['save_overlay'](io, header.read_bytes(), None,
                                                        used_limit=expected['page_count'])
                    require(all(observed[k] == expected[k] for k in observed)
                            and data_api['adjacent'](io) == fences and validate_data_scope() == windows,
                            'Populated Data pages or protected storage differ from the Recovery snapshot')
                    save(OUT/'data-continuity.json', observed, True)
                else:
                    require(load(CURRENT)['gpu_discovery'].get('latest_installed_root_boot_trial')
                            == pins['first_run']['path'],
                            'A later boot superseded the first Data snapshot')
            else:
                try:
                    data_api['initialize'](io, header, {data['sha256']!r}, archived, validate_data_scope, save)
                except BaseException as error:
                    if (archived/'data-header.claim.json').is_file():
                        stopped = load(CURRENT)
                        stopped.update(stop_device_operations=True, stop_device_reason=repr(error))
                        replace_state(stopped)
                    raise
            run(bundle, claim, record_result=record_result)''')
    source = source.replace('v583-protected-scope.pending', 'ios26-data-' + tag[:12] + '.pending')
    # Begin serial acquisition after the bounded Data preparation, so a full
    # preimage scan cannot consume the observer's 610-second window.
    a = source.index('    observer.start()\n')
    source = source[:a] + source[a:].replace('    observer.start()\n', '', 1)
    source = replace(source, "        require(listening.wait(5) and not serial['errors'], 'Serial monitor failed to initialize')\n", '')
    source = replace(source, '            run(bundle, claim, record_result=record_result)', '''            observer.start()
            require(listening.wait(5) and not serial['errors'], 'Serial monitor failed to initialize')
            run(bundle, claim, record_result=record_result)''')
    source = replace(source, '        observer.join(5)', '        if observer.ident is not None:\n            observer.join(5)')
    source = replace(source, 'Exact v583 one-shot archive verified offline.',
                     'Exact persistent Data one-shot archive verified offline.')
    compile(source, str(out / 'start.py'), 'exec')
    (out / 'start.py').write_text(source)
    print(out / 'start.py')


if __name__ == '__main__':
    main()
