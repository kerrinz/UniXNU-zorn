#!/usr/bin/env python3
"""Apply the recorded ScreenProbe overlay to a separate local HFSX clone."""

import argparse
import io
import json
from pathlib import Path
import runpy
import stat
import subprocess
import tarfile


HERE = Path(__file__).resolve().parent
REVISION = '7ac55ec64c96f7800d9818ce64c79670e7f02b67'
UPSTREAM = 'https://github.com/planetbeing/libdmg-hfsplus'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--overlay-receipt', type=Path, required=True)
    parser.add_argument('--hfs-source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    stage = runpy.run_path(str(HERE / 'stage-root.py'))
    shared = runpy.run_path(str(HERE.with_name('ios26-screen-probe-window2') / 'build-pair.py'))
    pin, verify, load = (shared[name] for name in ('pin', 'verify', 'load'))
    mount_image, require_path = (stage[key] for key in ('donor_image', 'require_path'))
    app, opener, job, clients, cache = (stage[key] for key in ('APP', 'OPENER', 'JOB', 'CLIENTS', 'CACHE'))
    out = args.out.resolve()
    out.mkdir()
    commands = out / 'commands.jsonl'

    def run(*arguments, timeout=60):
        cmd = list(map(str, arguments))
        result = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
        with commands.open('a') as stream:
            stream.write(json.dumps(dict(command=cmd, exit=result.returncode, stdout=result.stdout,
                                         stderr=result.stderr)) + '\n')
        result.check_returncode()
        return result.stdout

    receipt = load(args.overlay_receipt)
    donor = receipt['donor_image']
    original = Path(donor['image'])
    assert pin(original)['sha256'] == donor['sha256']
    assert not original.stat().st_mode & 0o222
    donor_record = original.parent / 'root-result297.json'
    baseline = load(donor_record)
    assert baseline['image'] == str(original) and baseline['sha256'] == donor['sha256']
    updates = receipt['replaced_inputs']
    assert clients in updates and set(updates) <= {clients, cache}
    expected_directories = {app, app + '/_CodeSignature'}
    expected_files = {opener, job, *updates, *[app + '/' + name for name in (
        'ScreenProbe', 'ScreenProbe.metallib', 'Info.plist', '_CodeSignature/CodeResources')]}

    archive = verify(Path(receipt['overlay']['path']), receipt['overlay'])
    additions = out / 'new-files.tar'
    contents = {}
    member_modes = {}
    update_args = []
    with tarfile.open(archive, 'r:') as packed, tarfile.open(additions, 'x', format=tarfile.USTAR_FORMAT) as new:
        assert len(packed.getmembers()) == len(expected_directories | expected_files)
        assert set(packed.getnames()) == expected_directories | expected_files
        for member in packed:
            name = member.name
            assert member.uid == member.gid == 0
            member_modes[name] = member.mode
            if name in expected_directories:
                assert member.isdir() and member.mode == 0o755
                new.addfile(member)
                continue
            assert member.isfile() and member.mode in (0o644, 0o755) and 0 < member.size < 4 * 1024**2
            data = packed.extractfile(member).read()
            contents[name] = data
            if name in updates:
                replacement = out / Path(name).name
                replacement.write_bytes(data)
                update_args.extend(('/' + name, replacement))
            else:
                new.addfile(member, io.BytesIO(data))
    assert contents[clients] == b'backboardd\nScreenProbe\n'
    before = {}
    with mount_image(original, out / 'donor-readonly') as mount:
        for name, expected in updates.items():
            path, mode = require_path(mount, name)
            observed = pin(path)
            assert all(observed[k] == expected[k] for k in ('bytes', 'sha256'))
            assert mode == member_modes[name]
            before[name] = path.stat()
        for name in (expected_directories | expected_files) - updates.keys():
            assert not (mount / name).exists() and not (mount / name).is_symlink()

    upstream = args.hfs_source.resolve()
    assert run('git', '-C', upstream, 'rev-parse', 'HEAD').strip() == REVISION
    assert not run('git', '-C', upstream, 'status', '--porcelain', '--untracked-files=no')
    build = out / 'hfs-tools'
    run('cmake', '-S', upstream, '-B', build, '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',
        '-DCMAKE_C_FLAGS=-Wno-error=implicit-function-declaration')
    run('cmake', '--build', build, '--target', 'hfsplus', '--parallel', '4')
    apply = out / 'apply-root-overlay'
    run('xcrun', 'clang', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O2', '-I', upstream / 'includes',
        HERE / 'apply-root-overlay.c', build / 'hfs/libhfs.a', build / 'common/libcommon.a', '-lz', '-o', apply)

    candidate = out / 'ios26-root-screen-probe446.UNSELECTED.hfsx'
    run('/bin/cp', '-c', original, candidate)
    assert not original.samefile(candidate) and candidate.stat().st_size == original.stat().st_size
    candidate.chmod(0o600)
    run(apply, candidate, additions, *update_args)
    candidate.chmod(0o400)

    after = {}
    scope = baseline['monitored_after_sha256']
    assert clients in scope and scope[clients] == updates[clients]['sha256']
    with mount_image(candidate, out / 'candidate-readonly') as mount:
        for name, mode in member_modes.items():
            path, actual_mode = require_path(mount, name, directory=name in expected_directories)
            assert actual_mode == mode
            if name in contents:
                assert path.read_bytes() == contents[name]
                after[name] = {k:v for k,v in pin(path).items() if k != 'path'}
            if name in before:
                current = path.stat()
                prior = before[name]
                assert (current.st_ino, current.st_uid, current.st_gid, current.st_nlink, current.st_flags) == (
                    prior.st_ino, prior.st_uid, prior.st_gid, prior.st_nlink, prior.st_flags)
        for name, digest in scope.items():
            if name not in updates:
                assert pin(mount / name)['sha256'] == digest, name
        assert {str(p.relative_to(mount)) for p in (mount / app).rglob('*')} == (
            {name for name in member_modes if name.startswith(app + '/')})
        run('/usr/bin/codesign', '--verify', '--strict', mount / app)
        run('/usr/bin/codesign', '--verify', '--strict', mount / opener)
        run('/usr/sbin/diskutil', 'verifyVolume', mount, timeout=180)
    assert pin(original)['sha256'] == donor['sha256']
    final = pin(candidate)
    assert final['bytes'] == donor['bytes'] and final['sha256'] != donor['sha256']
    result = dict(passed=True, donor=pin(original), donor_record=pin(donor_record), candidate=final,
                  overlay=pin(archive), overlay_receipt=pin(args.overlay_receipt), installed_members=after,
                  numeric_owner=[0, 0], preserved_monitored_files=len(scope) - len(scope.keys() & updates.keys()),
                  source=dict(repository=UPSTREAM, revision=REVISION, adapter=pin(HERE / 'apply-root-overlay.c')),
                  tool=pin(apply), command_log=pin(commands), filesystem_verified=True,
                  runtime_verified=False, root_installed=False, device_ready=False, phone_access=False)
    (out / 'compose-receipt.json').write_text(json.dumps(result, indent=2) + '\n')
    print(out / 'compose-receipt.json')


if __name__ == '__main__':
    main()
