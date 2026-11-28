"""Project the K80 video paths into the linked native GPU/display ICC voter."""
import json
from pathlib import Path


def stage_icc(repo, original, modified, pin, run):
    directory = repo / 'native/ios26-video'
    spec = json.loads((directory / 'ICC-SOURCES.json').read_text())
    for row in [*spec['native'], *spec['public'], *spec['header_variants']['ZornGen7IccInputs26.h']]:
        source = repo.parent / row['path']
        if pin(source)['sha256'] != row['sha256']:
            raise ValueError(f'ICC source changed: {source}')
    for row in spec['native']:
        source = repo.parent / row['path']
        for dest in (original, modified):
            with (dest / source.name).open('xb') as out:
                out.write(source.read_bytes())
    run(['/usr/bin/patch', '-p1', '-F0', '-i', str(directory / 'iris33-native-icc.patch')],
        modified, modified.parent / 'icc-patch.log')
    return spec['header_variants']


def check_icc(repo, folder, modified, pin, run):
    from iris_native_adt import load_sources
    import re
    spec, dt, _ = load_sources()
    tree = dt.read_fdt(Path(spec['recovery_fdt']['path']).read_bytes())
    def walk(node):
        yield node
        for child in node.children:
            yield from walk(child)
    nodes = list(walk(tree))
    handles = {n.scalar('phandle'): n for n in nodes if 'phandle' in n.properties}
    vidc, = (n for n in nodes if n.name == 'qcom,vidc@aa00000')
    names = vidc.strings('interconnect-names')
    assert names == ['venus-cnoc','venus-ddr','venus-llcc']
    cells = vidc.cells('interconnects')
    assert len(cells) == 12
    data = (modified/'ZornGen7IccHlosSource26.inc').read_text()
    providers = ['gem_noc','cnoc_cfg','mc_virt','mc_virt','mmss_noc','gem_noc']
    power = json.loads((repo/'native/ios26-video/IRIS33-POWER-SOURCES.json').read_text())
    platform, = (x for x in power['files'] if x['path'].endswith('/msm_vidc_pineapple.c'))
    public = repo.parent / platform['path']
    assert pin(public)['sha256'] == platform['sha256']
    for i,name in enumerate(names):
        route_key = 'video_' + name.split('-')[1]
        match = re.search(route_key + r'\[\]=\{([\d,]+)\}', data)
        ids = list(map(int,match[1].split(',')))
        assert [ids[0],ids[-1]] == [cells[4*i+1],cells[4*i+3]]
        for j in range(2):
            provider = handles[cells[4*i+2*j]]
            assert provider.scalar('#interconnect-cells') == 1
            assert provider.strings('compatible') == ['qcom,pineapple-' + providers[i*2+j]]
        high = int(re.search(r'\{\s*"'+name+r'",\s*\d+,\s*(\d+)\s*\}',public.read_text())[1])
        assert '{%s,%d,%d}' % (route_key,len(ids),high) in data
    out = folder/'icc-host'
    out.mkdir()
    shim = out/'IOKit'
    shim.mkdir()
    (shim/'IOLocks.h').write_text('''#pragma once
#include <cassert>
struct IORecursiveLock { unsigned depth=0; };
inline void IORecursiveLockLock(IORecursiveLock *l){++l->depth;}
inline void IORecursiveLockUnlock(IORecursiveLock *l){assert(l->depth);--l->depth;}
inline bool IORecursiveLockHaveLock(IORecursiveLock *l){return l->depth!=0;}
''')
    # Aggregate.cpp only uses the queued state and BCM of an independent
    # voter operation. This suite does not issue such operations.
    (out/'ZornGen7NativeIccVoterOperation.h').write_text(
        'namespace ZornGen7Icc { '
        'class NativeBcmVoterOperation {public: NativeBcm &bcm_;bool queued_;}; }\n')
    aggregate = json.loads((repo/'native/ios26-video/ICC-SOURCES.json').read_text())['aggregate']
    for row in aggregate:
        path = repo.parent/row['path']
        assert pin(path)['sha256'] == row['sha256']
        (out/path.name).write_bytes(path.read_bytes())
    source = repo/'native/ios26-video/Test/icc-bandwidth.cpp'
    test = out/'test'
    commands = [run(['clang++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                     '-I',str(out),'-I',str(modified),'-I',str(source.parent.parent),str(source),'-o',str(test)],
                    repo,out/'compile.log')]
    commands.append(run([str(test)],repo,out/'run.log'))
    receipt = dict(commands=commands,names=names,endpoints=cells,aggregate_sources=aggregate,
                   fdt=spec['recovery_fdt'],limits='Native request aggregation with synthetic provider completion. No hardware execution.')
    (out/'result.json').write_text(json.dumps(receipt,indent=2)+'\n')
    return receipt
