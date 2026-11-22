#!/usr/bin/env python3
"""Exercise the actual ScreenProbe submission on Mac Metal with an offscreen drawable."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO/'docs/evidence/k80-metal-screen-probe-run-v3-offline-2026-11-20.json'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir()
    tools = runpy.run_path(str(HERE.with_name('ios26-screen-probe-window2')/'build-pair.py'))
    verify, load = tools['verify'], tools['load']
    pair = load(args.pair)
    role = pair['builds']['K80_arm64e']
    receipt = load(verify(Path(role['path']),role))
    inputs = {Path(row['path']).name:verify(Path(row['path']),row) for row in receipt['sources']}
    app = inputs['ScreenProbe.mm'].read_text()
    first = app.index('- (SubmitResult)submit:')
    last = app.index('\n- (void)draw:',first)
    (args.out/'submit.inc').write_text(app[first:last])
    shader_pin = load(BASE)['Mac_offscreen']['shader_source']
    shader = verify(Path(shader_pin['path']),shader_pin)
    exe, pixels = args.out/'submit-fixture', args.out/'pixels.gray'
    command = ['xcrun','--sdk','macosx','clang++','-std=c++17','-fobjc-arc','-O2','-Wall','-Wextra','-Werror',
               '-I',str(inputs['ScreenProbe.mm'].parent),'-I',str(args.out),str(HERE/'check-submit.mm'),
               '-framework','Foundation','-framework','QuartzCore','-framework','Metal','-o',str(exe)]
    subprocess.run(command,check=True)
    run = [str(exe),str(shader),str(pixels)]
    message = subprocess.check_output(run,text=True,timeout=25).strip()
    codec = runpy.run_path(str(REPO/'scripts/inspect-ios26-screen-probe.py'))
    raw = pixels.read_bytes()
    assert len(raw)==960*960
    # The replay decoder consumes a 4:1 area-downsampled optical crop.
    gray = bytes(sum(raw[(y*4+dy)*960+x*4+dx] for dy in range(4) for dx in range(4))//16
                 for y in range(codec['SIDE']) for x in range(codec['SIDE']))
    values = [codec['decode_band'](gray,y) for y in codec['BAND_CENTERS']]
    assert values==[7,7,7],values
    result = dict(passed=True,model='Host Metal with controlled drawable and clock',
                  shader_source=shader_pin, build_id=pair['build_id'], compile=command, run=run,
                  pixels_sha256=hashlib.sha256(raw).hexdigest(), bands=values, app_branches=6,
                  phone_access=False, simulated_presentation=True, physical_screen_fps=None)
    (args.out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    print(message)
    print('PASS actual rendered frame ID 7 in all three scan bands')


if __name__ == '__main__':
    main()
