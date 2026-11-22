#!/usr/bin/env python3
"""Compare the exact source cache operations against the v421 implementation."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


HERE = Path(__file__).resolve().parent


def section(text, first, last):
    begin = text.index(first)
    return text[begin:text.index(last, begin)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--previous', type=Path, required=True)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True)
    deps, = (args.previous.parent/'objects').glob('*-MiniIOMobileFramebuffer.d')
    header, = [Path(word) for word in deps.read_text().split() if word.endswith('/HoujiPresent26.h')]
    previous, candidate = (p.resolve()/'MiniIOMobileFramebuffer.cpp' for p in (args.previous,args.source))
    pins, staging, plans = {}, [], []
    for role,path in (('before',previous),('after',candidate)):
        text = path.read_text()
        acquire = section(text, 'struct Zorn26PixelSpan {', '\n#endif\n\nextern "C" void redwood_tl')
        plan = section(text,'struct ZornCacheRows {','struct ZornStagedLayer420')
        plans.append(section(plan,'struct ZornCacheRows {','static bool zorn26AcquireRows421('))
        stage = section(text,'struct ZornStagedLayer420','\n#endif\n\nvoid\nIOMobileFramebuffer::presenter')
        stage += section(text,'    ZornStagedLayer420 stagedSources[','    // Invalidate the CPU-copy view')
        staging.append(stage)
        assert 'stagedSources[layer].pixels, stagedSources[layer].firstRow' in text
        macros = [line for line in text.splitlines() if line.startswith(('#define SWAP_LAYERS ', '#define SWAP_SOURCE('))]
        assert len(macros)==2
        (out/f'{role}.inc').write_text('\n'.join((*macros, '#if defined(ZORN_IOS26)', acquire, plan)))
        pins[role] = dict(path=str(path),sha256=hashlib.sha256(path.read_bytes()).hexdigest())
    assert staging[0]==staging[1] and plans[0]==plans[1]
    binary=out/'cache-fixture'
    command=['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror','-DZORN_IOS26=1',
             '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(out),'-I'+str(header.parent),
             str(HERE/'check.cpp'),'-o',str(binary)]
    subprocess.run(command,check=True)
    metrics=json.loads(subprocess.check_output([str(binary)],text=True,timeout=30))
    result=dict(passed=True, inputs=pins, selected_header=dict(path=str(header),
        sha256=hashlib.sha256(header.read_bytes()).hexdigest()), command=command, stats=metrics,
        used_source_rows_identical=True, staged_copy_and_owner_source_identical=True,
        mocked_cache_operations=True, phone_access=False, physical_screen_fps=None)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(metrics))


if __name__=='__main__':
    main()
