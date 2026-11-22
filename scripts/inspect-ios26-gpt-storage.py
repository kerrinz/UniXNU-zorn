#!/usr/bin/env python3
"""Check archived Recovery GPT reads against the fixed K80 root and BCB windows."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy


HERE = Path(__file__).resolve().parent
GPT = runpy.run_path(str(HERE/'inspect-zorn-gpt-archive.py'))
DESCRIPTOR = HERE.parent/'storage/unixnu64.json'


def protected_entry(gpt, name):
    matches = [(index, entry) for index, entry in gpt['entries'].items() if entry['name'] == name]
    if len(matches) != 1:
        raise ValueError(f'Missing or ambiguous {name} in the Recovery GPT copy')
    return matches[0]


def check(reference, primary, backup, descriptor):
    read = GPT['parse']
    retained = read(reference, 'primary')
    _, old_misc = protected_entry(retained, 'misc')
    expected = descriptor['partition']
    partition = {key:expected[key] for key in ('name','type_guid','unique_guid','first_lba','last_lba')}
    partition['attributes'] = '0x0000000000000000'
    slots, tables = {}, {}
    for role, data, lba, peer, offset in (('primary',primary,1,64049151,8192),
                                          ('backup',backup,64049151,1,0)):
        current = read(data,role)
        tables[role] = current
        if (current['current_lba'],current['alternate_lba'],current['table_offset']) != (lba,peer,offset):
            raise ValueError(f'{role} GPT lies outside the fixed read windows')
        unixnu_index, unixnu = protected_entry(current, 'unixnu')
        misc_index, misc = protected_entry(current, 'misc')
        if unixnu != partition:
            raise ValueError(f'{role} iOS partition no longer matches the compiled root and log extents')
        if misc != old_misc:
            raise ValueError(f'{role} Recovery BCB partition identity or extent changed')
        slots[role] = dict(unixnu=unixnu_index,misc=misc_index)
    if slots['primary'] != slots['backup']:
        raise ValueError('The GPT copies expose different block device indices for the protected partitions')
    return dict(verified=True, iOS_partition=partition, recovery_BCB_partition=old_misc,
                fixed_log_absolute_lba=partition['first_lba']+descriptor['log']['relative_lba'],
                indices=slots['primary'], GPT_arrays_identical=GPT['compatible_pair'](
                    tables['primary'],tables['backup']),
                authorizes_boot=False, device_access=False)


def capture_recovery_inputs(io, reference_primary, descriptor, archive):
    """Read through an existing, deadline-bounded K80 Recovery transport."""
    from zorn_recovery_identity import PROPERTIES, inspect_recovery

    def identity():
        if (io.adb_call('get-serialno') != '92988a43'
                or io.adb_call('shell','getprop','ro.product.device') != 'zorn'
                or io.adb_call('shell','getprop','ro.boot.slot_suffix') != '_a'):
            raise ValueError('The current Recovery target is outside the K80 slot A scope')
        return inspect_recovery({name:io.adb_call('shell','getprop',name) for name in PROPERTIES})

    before = identity()
    if (io.adb_call('shell','blockdev','--getss','/dev/block/sda') != '4096'
            or io.adb_call('shell','blockdev','--getsize64','/dev/block/sda') != str(64049152*4096)):
        raise ValueError('The live K80 Recovery LUN geometry changed')
    primary = io.read('/dev/block/sda',0,6)
    backup = io.read('/dev/block/sda',64049147,5)
    report = check(reference_primary,primary,backup,descriptor)
    for name, index in report['indices'].items():
        if io.adb_call('shell','readlink','-f','/dev/block/by-name/'+name) != f'/dev/block/sda{index}':
            raise ValueError(f'The live {name} block device differs from the GPT copies')
    if before != identity():
        raise ValueError('The Recovery instance changed while reading GPT')
    records = {}
    for role, data in (('primary',primary),('backup',backup)):
        path = archive/(role+'_GPT')
        with path.open('xb') as stream:
            stream.write(data)
        records[role+'_GPT'] = dict(path=str(path.resolve()), sha256=hashlib.sha256(data).hexdigest())
    return dict(report, device_access=True, recovery_identity=before, gpt_inputs=records)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    roles = ('reference-primary','observed-primary','observed-backup')
    for role in roles:
        parser.add_argument('--'+role, type=Path, required=True)
    args = parser.parse_args()
    try:
        data, pins = {}, {}
        for role in roles:
            data[role],pins[role] = GPT['read_window'](getattr(args,role.replace('-','_')),role.rsplit('-',1)[1])
        result = check(*(data[role] for role in roles), json.loads(DESCRIPTOR.read_text()))
    except (OSError, ValueError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(dict(result, inputs=pins),indent=2))


if __name__ == '__main__':
    main()
