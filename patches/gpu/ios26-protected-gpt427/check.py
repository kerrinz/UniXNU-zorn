#!/usr/bin/env python3
"""Run actual native log-window validation with archived and modified GPT files."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import struct
import subprocess
import zlib


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
PREVIOUS = HERE.with_name('ios26-record-gpt426')
FIXTURE_SHA = '676122ce879cf5e200a0d893234f02ae9ec0ed395c224895c9d7f478f7da3607'
PAGE = 4096


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def modify(window, role, field, *, recalculate=True):
    data = bytearray(window)
    h, t = (PAGE, 2*PAGE) if role == 'primary' else (4*PAGE, 0)
    entry = t + 34*128
    if field == 'missing':
        data[entry:entry+128] = bytes(128)
    elif field == 'moved':
        struct.pack_into('<Q',data,entry+32,47271681)
    elif field == 'overlap':
        # Move a different partition into the verified log window.
        struct.pack_into('<QQ',data,t+30*128+32,49563392,49563392)
    elif field == 'duplicate_guid':
        data[t+30*128+16:t+30*128+32] = data[entry+16:entry+32]
    elif field == 'misc_moved':
        struct.pack_into('<Q',data,t+10*128+32,1025)
    elif field == 'peer':
        struct.pack_into('<Q',data,h+32,7)
    elif field == 'array_crc':
        data[t+30*128+48] ^= 1
    else:
        raise ValueError(field)
    if recalculate:
        struct.pack_into('<I',data,h+88,zlib.crc32(data[t:t+8192]))
        struct.pack_into('<I',data,h+16,0)
        struct.pack_into('<I',data,h+16,zlib.crc32(data[h:h+92]))
    return bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dependencies', type=Path)
    parser.add_argument('header', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True)
    earlier = runpy.run_path(str(PREVIOUS/'check.py'))
    windows = earlier['review_gpt']()
    files = {name:Path(row['path']) for name,row in windows.items()}
    raw = {key:path.read_bytes() for key,path in files.items()}
    data_paths = earlier['source_inputs'](args.dependencies.resolve())
    log_writer = data_paths['ZornPlatformRecordIo26.inc']
    relative = '../../../board/zorn/platform-base/ufs-read/ZornUnixnu64.h'
    resolved, = {word for word in args.dependencies.read_text().split() if word.endswith('/'+relative)}
    linked_include_root = resolved.removesuffix('/'+relative)
    assert Path(resolved).resolve() == data_paths['ZornUnixnu64.h']
    fixture = PREVIOUS/'check.cpp'
    assert sha(fixture) == FIXTURE_SHA
    test = out/'native-writer.cpp'
    test.write_text(fixture.read_text().split('int main(int argc, char **argv)',1)[0] + '''
int main(int argc, char **argv)
{
    assert(argc == 4);
    using namespace ZornUfsCore26;
    selectedPrimary = readWindow<6 * 4096>(argv[1]);
    selectedBackup = readWindow<5 * 4096>(argv[2]);
    Hp26Record record{};
    memcpy(record.run_id, kZornPlatformRecordTrial, 16);
    const char wanted = argv[3][0];
    assert(wanted == '2' || wanted == '4' || wanted == '5');
    check(record, unsigned(wanted - '0'), wanted == '5',
          wanted == '5' ? kIOReturnSuccess : kIOReturnNotPermitted);
}
''')
    xnu, = (REPO.parent/'references/ios26-build-inputs-20261107/xnu-12377-source').glob('xnu-*')
    crc_source = xnu/'bsd/libkern/crc32.c'
    # Only the kernel-only imports of Apple's otherwise portable implementation.
    system = out/'host-headers/sys'
    system.mkdir(parents=True)
    (system/'systm.h').write_text('#include <stdint.h>\n#include <stddef.h>\n')
    common = ['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    crc = out/'xnu-crc32.o'
    compile_crc = ['xcrun','clang',*common,'-I'+str(system.parent),'-c',str(crc_source),'-o',str(crc)]
    subprocess.run(compile_crc,check=True,timeout=30)
    exe = out/'native-writer'
    compile_writer = ['xcrun','clang++','-std=c++17',*common,'-Wall','-Wextra','-Werror',
                      '-I'+str(xnu/'libkern'),'-I'+str(data_paths['ZornUnixnu64.h'].parent),
                      '-I'+linked_include_root,
                      '-DLINKED_GPT_HEADER="'+str(args.header.resolve())+'"',
                      '-DLINKED_RECORD_IMPL="'+str(log_writer)+'"',str(test),str(crc),'-o',str(exe)]
    subprocess.run(compile_writer,check=True,timeout=30)
    host = runpy.run_path(str(REPO/'scripts/inspect-ios26-gpt-storage.py'))
    descriptor = json.loads((REPO/'storage/unixnu64.json').read_text())
    scenarios = []

    def exercise(name, primary, backup, reads, host_allowed):
        command = [str(exe),str(primary),str(backup),str(reads)]
        subprocess.run(command,check=True,timeout=10)
        try:
            host['check'](raw['reference_primary'],primary.read_bytes(),backup.read_bytes(),descriptor)
        except ValueError:
            assert not host_allowed, name
        else:
            assert host_allowed, name
        scenarios.append(dict(name=name,native_reads=reads,native_writes=int(reads==5),host_allowed=host_allowed))

    for left in ('reference','observed'):
        for right in ('reference','observed'):
            exercise(left+'/'+right,files[left+'_primary'],files[right+'_backup'],5,True)
    for role, first in (('primary',2),('backup',4)):
        for fault in ('missing','moved','overlap','duplicate_guid','peer','array_crc','misc_moved'):
            path = out/f'{role}-{fault}.bin'
            path.write_bytes(modify(raw['observed_'+role],role,fault,recalculate=fault!='array_crc'))
            pair = [path if side==role else files['observed_'+side] for side in ('primary','backup')]
            exercise(role+'/'+fault,*pair,5 if fault=='misc_moved' else first,False)
    result = dict(passed=True,scenarios=scenarios,source_crc={'path':str(crc_source),'sha256':sha(crc_source)},
                  native_log_source={'path':str(log_writer),'sha256':sha(log_writer)},
                  log_absolute_lba=49563392,original_command_shape_and_FUA_checked=True,
                  commands=[compile_crc,compile_writer],device_access=False)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    print(f'PASS {len(scenarios)} GPT scenarios through native log writer and Recovery storage review')


if __name__ == '__main__':
    main()
