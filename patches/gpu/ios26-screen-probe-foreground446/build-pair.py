#!/usr/bin/env python3
"""Build the paired ScreenProbe apps and one bounded K80 foreground launcher."""

import argparse
import json
from pathlib import Path
import plistlib
import runpy
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO / 'docs/evidence/k80-metal-screen-probe-v419-local-signature-offline-2026-11-20.json'
JOB_LABEL = 'org.unixnu.zorn.screen-probe446'
OPENER = 'zorn-open-screen-probe'
FILES = ('ScreenProbe', 'ScreenProbe.metallib', 'Info.plist', '_CodeSignature/CodeResources')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel-candidate', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--runtime-metal-probe', action='store_true',
                        help='Use iPhoneOS bundle metadata and discover Metal at runtime')
    parser.add_argument('--volatile-system-registration', action='store_true',
                        help='Build the K80 launcher with the guarded system registrar')
    parser.add_argument('--registration-reasons', action='store_true',
                        help='Report distinct failures from the guarded registrar')
    args = parser.parse_args()
    if args.registration_reasons and not args.volatile_system_registration:
        parser.error('--registration-reasons requires --volatile-system-registration')
    tools = runpy.run_path(str(HERE.with_name('ios26-screen-probe-window2') / 'build-pair.py'))
    pin, verify, load, roles = (tools[name] for name in ('pin', 'verify', 'load', 'ROLES'))
    signed_baseline = load(BASE)['signed_pair']
    artifact = load(verify(Path(signed_baseline['path']), signed_baseline))
    pair_row = artifact['source_pair']
    original_pair = load(verify(Path(pair_row['path']), pair_row))
    original_builds = {role:load(verify(Path(row['path']), row)) for role, row in original_pair['builds'].items()}
    k80, sheng = (original_builds[role] for role in roles)
    if k80['sources'] != sheng['sources'] or k80['build_id'] != original_pair['build_id']:
        raise ValueError('The baseline implementations or build identity differ')
    shader = verify(Path(k80['retained_metallib']['path']), k80['retained_metallib'])

    out = args.out.resolve()
    out.mkdir()
    source = out / 'source'
    source.mkdir()
    for item in k80['sources']:
        origin = verify(Path(item['path']), item)
        shutil.copyfile(origin, source / origin.name)
    patches = [HERE / name for name in ('schedule.patch', 'application.patch')]
    if args.runtime_metal_probe:
        patches.append(HERE.with_name('ios26-screen-probe-metadata451') / 'manifest.patch')
    subprocess.run(['git', 'apply', '--whitespace=error', *patches], cwd=source, check=True)

    candidate = args.kernel_candidate.resolve()
    source_bindings = load(candidate / 'inputs.json')
    kernel_header = candidate / 'source/ZornScreenProbeSync401.h'
    dependencies = load(candidate / 'scene-dependencies.json')
    header = pin(source / kernel_header.name)
    if (source_bindings['live_te'] != 0 or
            source_bindings['changed_sources'][kernel_header.name]['after'] != header['sha256'] or
            dependencies[str(kernel_header)] != header['sha256'] or pin(kernel_header)['sha256'] != header['sha256']):
        raise ValueError('The app schedule differs from the linked manual-mode kernel')
    receipt = load(candidate / 'verified-offline.json')
    if receipt['boot_tag'] != source_bindings['boot_tag']:
        raise ValueError('The candidate boot identity differs')

    builds = {}
    deployed = {}
    for role, arch in roles.items():
        build = out / role
        subprocess.run([sys.executable, '-B', str(source / 'build.py'), '--arch', arch,
                        '--metallib', str(shader), '--out', str(build)], check=True)
        builds[role] = pin(build / 'build.json')
        application = out / 'signed' / role / 'ScreenProbe.app'
        shutil.copytree(build / application.name, application)
        subprocess.run(['/usr/bin/codesign', '--sign', '-', '--timestamp=none', application], check=True)
        subprocess.run(['/usr/bin/codesign', '--verify', '--strict', application], check=True)
        deployed[role] = {name:pin(application / name) for name in FILES}
    a, b = (load(Path(builds[role]['path'])) for role in roles)
    if (a['build_id'] != b['build_id'] or a['sources'] != b['sources'] or
            not a['aligned_K80_schedule'] or b['aligned_K80_schedule']):
        raise ValueError('The two target builds differ beyond the selected role')
    for name in ('ScreenProbe.metallib', 'Info.plist'):
        if len({files[name]['sha256'] for files in deployed.values()}) != 1:
            raise ValueError('The signed workloads or metadata differ')
    result = dict(original_pair=pair_row, wire_version=3, K80_sync_version=401,
                  build_id=a['build_id'], builds=builds, signed_files=deployed,
                  pacing_version=1, frame_timing_version=1, schedule_header=header,
                  kernel_verify=pin(candidate / 'verified-offline.json'),
                  kernel_source_binding=pin(candidate / 'inputs.json'), patches=[pin(p) for p in patches],
                  installed=False, allow_boot=False, phone_access=False)
    pair = out / 'pair.json'
    pair.write_text(json.dumps(result, indent=2) + '\n')

    binary = out / OPENER
    opener_source = HERE / 'OpenScreenProbe.mm'
    launcher_inputs = {'source': pin(opener_source)}
    opener_entitlements = {'com.apple.springboard.launchapplications': True}
    if args.volatile_system_registration:
        registrar = REPO.parent / 'UniXNU-houji/userland/apps/HoujiSystemApps.m'
        registrar_pin = pin(registrar)
        if registrar_pin['sha256'] != '2383b28b5bdb29c6079025347137b01eb00e0b0449aad5824b3771d427a985c4':
            raise ValueError('Unexpected UniXNU-houji system registration source')
        launcher_delta = HERE.with_name('ios26-screen-probe-registration452') / 'launcher.patch'
        copied = source / opener_source.name
        shutil.copyfile(opener_source, copied)
        subprocess.run(['git', 'apply', '--whitespace=error', launcher_delta], cwd=source, check=True)
        opener_source = copied
        launcher_inputs.update(delta=pin(launcher_delta), upstream=registrar_pin,
                               upstream_commit='65932c3c05e3967b9648d100a3a7f42b6682fe57')
        opener_entitlements['com.apple.lsapplicationworkspace.rebuildappdatabases'] = True
        if args.registration_reasons:
            reasons = HERE.with_name('ios26-registration-reasons454') / 'launcher-reasons.patch'
            subprocess.run(['git', 'apply', '--whitespace=error', reasons], cwd=source, check=True)
            launcher_inputs['reason_delta'] = pin(reasons)
    entitlements = out / 'opener.entitlements.plist'
    entitlements.write_bytes(plistlib.dumps(opener_entitlements))
    command = [a['compiler']['path'], '-target', a['target'], '-isysroot', a['sdk'], '-std=c++17',
               '-fobjc-arc', '-O2', '-fstack-protector-strong', '-Wall', '-Wextra', '-Werror',
               '-I', str(source), '-framework', 'Foundation', str(opener_source), '-o', str(binary)]
    subprocess.run(command, check=True)
    sign = ['/usr/bin/codesign', '--force', '--sign', '-', '--timestamp=none', '--entitlements',
            str(entitlements), str(binary)]
    subprocess.run(sign, check=True)
    subprocess.run(['/usr/bin/codesign', '--verify', '--strict', binary], check=True)
    job = out / (JOB_LABEL + '.plist')
    job.write_bytes(plistlib.dumps(dict(Label=JOB_LABEL, ProgramArguments=['/redwood/sbin/' + OPENER],
                                       UserName='mobile', GroupName='mobile', ProcessType='Background',
                                       StandardOutPath='/dev/console', StandardErrorPath='/dev/console',
                                       RunAtLoad=True, KeepAlive=False)))
    summary = dict(pair=pin(pair), job=pin(job), opener=pin(binary), opener_source=pin(opener_source),
                   entitlements=pin(entitlements), opener_compile=command, opener_sign=sign,
                   schedule_lead_us=10000000, phone_access=False, root_installed=False)
    if args.volatile_system_registration:
        summary['registration_inputs'] = launcher_inputs
    (out / 'deployment.json').write_text(json.dumps(summary, indent=2) + '\n')
    print(pair)


if __name__ == '__main__':
    main()
