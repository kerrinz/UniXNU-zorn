#!/usr/bin/env python3
"""Restore native 23G90 install coordination triggers in an independent uncached root."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import runpy
import stat
import subprocess

HERE = Path(__file__).resolve().parent
CONTROL = runpy.run_path(str(HERE.parents[1] / 'ios26/userland/builtin-apps/compose-placeholder-control.py'))
JOB = 'System/Library/LaunchDaemons/com.apple.installcoordinationd.plist'
STOCK_SHA = '5f5dbb50db630511d8c264f990fa9268ef7650be8cf5333c9eda3bd0bb8f8c5a'
FIELDS = ('LaunchEvents', 'KeepAlive')


def restore(previous, stock):
    if hashlib.sha256(stock).hexdigest() != STOCK_SHA:
        raise ValueError('Expected the original 23G90 installcoordinationd job')
    original = plistlib.loads(stock)
    job = plistlib.loads(previous)
    if any(key in job for key in FIELDS):
        raise ValueError('Expected both stock triggers to be absent')
    differences = {key for key in job.keys() | original.keys() if job.get(key) != original.get(key)}
    if differences - set(FIELDS) - {'StandardErrorPath', 'StandardOutPath'}:
        raise ValueError('Unexpected change to the installation service')
    job.update({key: original[key] for key in FIELDS})
    fmt = plistlib.FMT_BINARY if previous.startswith(b'bplist00') else plistlib.FMT_XML
    return plistlib.dumps(job, fmt=fmt, sort_keys=False)


def metadata(path):
    st = path.lstat()
    if not stat.S_ISREG(st.st_mode) or path.resolve() != path or st.st_nlink != 1:
        raise ValueError('Expected an ordinary single-link launch job')
    return (st.st_ino, st.st_mode, st.st_uid, st.st_gid, st.st_flags)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('composition', 'stock-job', 'out'):
        parser.add_argument('--' + key, type=Path, required=True)
    args = parser.parse_args()
    pin = CONTROL['pin']
    base = json.loads(args.composition.read_text())
    source = Path(base['candidate']['path'])
    if not (base['passed'] and base['filesystem_verified'] and not base['root_installed']
            and source.resolve() == source and not source.stat().st_mode & 0o222
            and pin(source) == base['candidate']):
        raise ValueError('Expected the verified immutable root')
    out = args.out.resolve()
    out.mkdir()
    mount_ro = CONTROL['MOUNTS']['donor_image']
    with mount_ro(source, out/'source-ro') as m:
        if os.path.lexists(m/'System/Library/xpc/launchd.plist'):
            raise ValueError('This comparison requires the loose launch job configuration')
        job = m/JOB
        before_stat = metadata(job)
        previous = job.read_bytes()
    updated = restore(previous, args.stock_job.read_bytes())
    candidate = out/'ios26-root-coordination-events.hfsx'
    subprocess.run(['/bin/cp', '-c', source, candidate], check=True)
    if source.samefile(candidate) or candidate.stat().st_size != source.stat().st_size:
        raise ValueError('Independent root clone required')
    candidate.chmod(0o600)
    try:
        with CONTROL['writable_clone'](candidate, out/'candidate-rw') as m:
            job = m/JOB
            if metadata(job)[0] != before_stat[0] or job.read_bytes() != previous:
                raise ValueError('Job preimage differs')
            with job.open('r+b') as stream:
                stream.write(updated)
                stream.truncate()
                stream.flush()
                os.fsync(stream.fileno())
    finally:
        candidate.chmod(0o400)
    with mount_ro(candidate, out/'candidate-ro') as m:
        if metadata(m/JOB) != before_stat or (m/JOB).read_bytes() != updated:
            raise ValueError('Launch job readback or metadata differs')
        observer = base.get('observer')
        if base.get('isolated_migration'):
            if not observer or observer['launchd_cache_present']:
                raise ValueError('Expected the existing uncached RAM Data observer')
            for role, name, mode in (
                    ('program', 'usr/libexec/zorn-app-check', 0o755),
                    ('job', 'System/Library/LaunchDaemons/org.unixnu.zorn.stock-migration.plist', 0o644)):
                path, actual_mode = CONTROL['MOUNTS']['require_path'](m, name)
                if (actual_mode != mode or pin(path)['sha256'] != observer[role]['sha256']
                        or pin(Path(observer[role]['path'])) != observer[role]):
                    raise ValueError('Archived observer differs from the composed root')
            if pin(Path(observer['wire']['path'])) != observer['wire']:
                raise ValueError('Archived observer wire definition changed')
            subprocess.run(['/usr/bin/codesign', '--verify', '--strict', m/'usr/libexec/zorn-app-check'],
                           check=True, timeout=30)
        with (out/'fsck.log').open('x') as log:
            subprocess.run(['/usr/sbin/diskutil', 'verifyVolume', m], stdout=log,
                           stderr=subprocess.STDOUT, check=True, timeout=180)
    report = dict(donor=base['donor'], candidate=pin(candidate), previous=base['candidate'],
                  source_composition=pin(args.composition.resolve()), stock_job=pin(args.stock_job.resolve()),
                  job_path=JOB, restored_fields=FIELDS, previous_job_sha256=hashlib.sha256(previous).hexdigest(),
                  candidate_job_sha256=hashlib.sha256(updated).hexdigest(), job_metadata=before_stat,
                  isolated_migration=base.get('isolated_migration', False), passed=True,
                  filesystem_verified=True, root_installed=False, phone_access=False)
    if base.get('isolated_migration'):
        report['observer'] = observer
    (out/'compose-receipt.json').write_text(json.dumps(report, indent=2)+'\n')


if __name__ == '__main__':
    main()
