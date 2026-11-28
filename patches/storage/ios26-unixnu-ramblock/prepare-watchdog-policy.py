#!/usr/bin/env python3
"""Prepare a bounded watchdogd launch policy from the exact retained Data snapshot."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import runpy
import stat

HERE = Path(__file__).resolve().parent
LABEL = 'com.apple.watchdogd'
POLICY = 'db/com.apple.xpc.launchd/disabled.plist'
LIMIT = 2048


def amended_policy(raw, allow_empty=False):
    if (not raw and not allow_empty) or len(raw) > LIMIT:
        raise ValueError('Existing launch policy exceeds the bounded input')
    value = {} if not raw else plistlib.loads(raw)
    if not isinstance(value, dict) or any(not isinstance(k, str) or type(v) is not bool
                                          for k, v in value.items()):
        raise ValueError('Expected the original boolean launch-job dictionary')
    if value.get(LABEL) is True:
        raise ValueError('watchdogd is already disabled')
    value[LABEL] = True
    result = plistlib.dumps(value, fmt=plistlib.FMT_XML, sort_keys=True)
    if len(result) > LIMIT:
        raise ValueError('Amended policy exceeds the bounded output')
    return result


def header(record):
    old, new = bytes.fromhex(record['before_hex']), bytes.fromhex(record['after_hex'])
    if amended_policy(old, allow_empty=True) != new:
        raise ValueError('Policy must change only the watchdogd disabled state')
    def array(name, raw):
        body = ','.join(map(str, raw)) if raw else '0'
        return 'static const unsigned char ' + name + '[] = {' + body + '};\n'
    create = f'#define ZORN26_POLICY_CREATE {1 if not old else 0}\n'
    return create + array('zorn26PolicyBefore', old) + array('zorn26PolicyAfter', new)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--snapshot', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    a = p.parse_args()
    api = runpy.run_path(str(HERE.with_name('ios26-stock-app-view')/'inspect-data.py'))
    proof = json.loads(a.snapshot.read_text())
    image = a.snapshot.resolve().with_name('journal-replay.hfsx')
    if not proof['journal_replay_on_local_clone'] or not proof['read_only_mount'] or (
            api['PIN'](image)['sha256'] != proof['inspected_image_sha256']):
        raise ValueError('Expected the verified local Data snapshot')
    out = a.out.resolve()
    out.mkdir()
    with api['MOUNT'](image, out/'readonly') as volume:
        node = volume/POLICY
        try:
            info = node.lstat()
        except FileNotFoundError:
            raw = b''
        else:
            if (node.resolve() != node or not stat.S_ISREG(info.st_mode)
                    or (info.st_uid, info.st_gid, stat.S_IMODE(info.st_mode), info.st_nlink) != (0, 0, 0o644, 1)):
                raise ValueError('Unexpected original launch policy identity')
            raw = node.read_bytes()
        marker = volume/'db/com.apple.xpc.launchd/disabled.migrated'
        st = marker.lstat()
        if marker.resolve() != marker or not stat.S_ISREG(st.st_mode) or st.st_uid != 0:
            raise ValueError('Expected the existing native override migration marker')
    changed = amended_policy(raw, allow_empty=True)
    record = dict(snapshot=api['PIN'](a.snapshot.resolve()), run=proof['run'],
                  path='/private/var/'+POLICY, before_hex=raw.hex(), after_hex=changed.hex(),
                  before_sha256=hashlib.sha256(raw).hexdigest(),
                  after_sha256=hashlib.sha256(changed).hexdigest(),
                  changed_label=LABEL, independent_recovery_watchdog_retained=True,
                  purpose='Explicit board bring-up policy; no watchdog backend emulation',
                  reference_repository='https://github.com/UniXNU/UniXNU-sheng',
                  reference_revision='6a3d35c02504b712897799c5481952a61761325d',
                  reference_path='package/BootWatchdogPolicy.c')
    header(record)
    (out/'policy.json').write_text(json.dumps(record, indent=2)+'\n')
    print(out/'policy.json')


if __name__ == '__main__':
    main()
