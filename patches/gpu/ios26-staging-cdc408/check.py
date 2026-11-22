#!/usr/bin/env python3
"""Exercise staged ownership, the CDC writer and exact-boot replay."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import sys


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]


def replace(data, edits):
    for old, new in edits.items():
        assert data.count(old) == 1, old
        data = data.replace(old,new)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build',type=Path)
    parser.add_argument('--reference',type=Path,required=True)
    args = parser.parse_args()
    build = args.build.resolve()
    source, out = build/'source',build/'host-tests/staging-cdc'
    out.mkdir(parents=True)
    owner = (source/'MiniIOMobileFramebuffer.cpp').read_text()
    assert 'if (wrotePixels)\n            fZornScaledStageTrace408.noteCompletion' in owner
    assert owner.index('zornScaledStage408 = fb->fZornScaledStageTrace408;') < owner.index(
        '__atomic_store_n(&zornSustainedPublished400')
    previous = HERE.with_name('ios26-scaled-source-staging407')
    control = out/'stage-owner.cpp'
    control.write_text(replace((previous/'check.cpp').read_text(), {
        '#include "ZornGen7Present26.h"': '#include "ZornGen7Present26.h"\n#include "ZornScaledStageTrace408.h"',
        'bool fRecDone=false,fZornScaledStageReported407=false,live=true,expired=false;':
            'bool fRecDone=false,live=true,expired=false;\n    ZornScaledStageTrace408::Summary fZornScaledStageTrace408;',
    }))
    driver = out/'check-owner.py'
    driver.write_text(replace((previous/'check.py').read_text(), {
        'HERE=Path(__file__).resolve().parent': f'HERE=Path({str(previous)!r})',
        r"('static constexpr size_t ZornScaledStageBytes407', '\n\n')":
            r"('static constexpr size_t ZornScaledStageBytes407', '\nstatic TUNABLE')",
        "str(HERE/'check.cpp')": repr(str(control)),
        "'v406_issuer_held','v407_issuer_held','v407_total_cpu'":
            "'direct_issuer_held','staged_issuer_held','staged_total_cpu'",
    }))
    subprocess.run([sys.executable,'-B',str(driver),'--source',str(source),'--out',str(out/'ownership')],check=True)
    ufs = (source/'ZornUfsOwner26.cpp').read_text()
    start = ufs.index('    ZornSustainedScanout400::Summary sustained{};')
    end = ufs.index('    if(size){p->emittedPoint',start)
    (out/'append.inc').write_text(ufs[start:end])
    executable = out/'check-wire'
    command = ['xcrun','clang++','-std=c++17','-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all',
               '-I',str(source),'-I',str(out),str(HERE/'check.cpp'),'-o',str(executable)]
    subprocess.run(command,check=True)
    sys.path.insert(0,str(REPO/'scripts'))
    script = REPO/'scripts/inspect-ios26-stage408.py'
    replay = runpy.run_path(str(script))
    reference = args.reference.resolve().read_bytes()
    old_tag = reference.split(b' ', 4)[3].decode('ascii')
    tag = json.loads((build/'verified-offline.json').read_text())['boot_tag']
    baseline = reference.replace(b'K80 GPU PROGRESS '+old_tag.encode(),b'K80 GPU PROGRESS '+tag.encode())
    legacy, norm = replay['inspect'](baseline,tag)
    assert norm==baseline and legacy['stage_summary'] is None
    session = legacy['sustained_summary']
    suffix = subprocess.check_output([str(executable),str(session['start_us'])])
    field = replay['FIELD']
    assert suffix.startswith(field)
    n = legacy['queue_admission_prefix']['progress_frames']
    parts = baseline.split(b'\r\n',n)
    indices = [i for i in range(n) if b',ls400=' in parts[i]]
    assert len(indices)>1
    for i in indices:
        parts[i] += suffix
    capture = b'\r\n'.join(parts)
    report, normalized = replay['inspect'](capture,tag)
    assert normalized==baseline and report['stage_summary_copies']==len(indices)
    summary = report['stage_summary']
    assert summary['staged_DSI_completions']==980 and summary['direct_DSI_completions']==420
    assert summary['copy_max_us']==202
    assert summary['bytes_copied']==11225088000 and report['physical_screen_fps'] is None
    wire = out/'synthetic.raw'
    wire.write_bytes(capture)
    decoded = json.loads(subprocess.check_output([sys.executable,'-B',str(script),str(wire),'--boot-tag',tag,'--require-stage'], text=True))
    assert decoded==report

    def reject(raw, reason):
        try:
            replay['inspect'](raw,tag)
        except ValueError as error:
            assert reason in str(error), error
        else:
            raise AssertionError('Inconsistent stage records accepted')

    start_us = format(session['start_us'],'x').encode()
    reject(capture.replace(field+start_us,field+b'1'), 'counters and sustained')
    duplicate = parts.copy()
    index = indices[0]
    short = duplicate[index].split(b',ds381=')[0]
    assert short != duplicate[index] and b',ls400=' not in short
    duplicate[index] = short + b',ls400=' + duplicate[index].split(b',ls400=',1)[1] + suffix
    reject(b'\r\n'.join(duplicate), 'appears twice')
    reject(capture.replace(suffix,suffix[:-1]+b'0',1), 'changed after publication')
    orphans = parts.copy()
    index = indices[0]
    orphans[index] = orphans[index].split(b',ls400=')[0]+suffix
    reject(b'\r\n'.join(orphans), 'same-line sustained')
    reject(capture.replace(suffix,suffix.replace(b'/3d4/',b'/ff0/')), 'counters and sustained')
    prefix = parts[indices[0]]
    oversized = parts.copy()
    oversized[indices[0]] = prefix+b'x'*(3072-len(prefix)+1)
    reject(b'\r\n'.join(oversized), 'exceeds source limit')
    for requested in (b'0',b'1'):
        no_stage = field+start_us+b'/'+requested+b'/0/0/0/0/0/0/0/ff0'
        decoded, _ = replay['inspect'](capture.replace(suffix,no_stage),tag)
        summary = decoded['stage_summary']
        assert summary['requested']==(requested==b'1') and not summary['buffer_bytes'] and not summary['snapshots']
        assert summary['direct_DSI_completions']==1400
    record = dict(passed=True, model='Exact formatter and synthetic CDC replay', result=report,
                  command=command, negative_controls=6, ownership=str(out/'ownership/result.json'),
                  wire_sha256=hashlib.sha256(capture).hexdigest(), physical_screen_fps=None)
    (out/'result.json').write_text(json.dumps(record,indent=2,sort_keys=True)+'\n')
    print('PASS staged ownership, same-line CDC, validated counts, and six refused archives')


if __name__ == '__main__':
    main()
