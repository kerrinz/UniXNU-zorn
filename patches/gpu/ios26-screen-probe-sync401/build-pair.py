#!/usr/bin/env python3
"""Build both ScreenProbe roles against the same reviewed v401 clock contract."""

import argparse
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
V3 = ROOT/'docs/evidence/k80-metal-screen-probe-run-v3-offline-2026-11-20.json'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    helpers = runpy.run_path(str(HERE.with_name('ios26-screen-probe-window2')/'build-pair.py'))
    pins, verified, load, roles = (helpers[name] for name in ('pin', 'verify', 'load', 'ROLES'))
    previous = load(V3)
    retained = load(verified(Path(previous['build_pair']['path']), previous['build_pair']))
    inputs = {}
    for role in roles:
        receipt = retained['builds'][role]
        inputs[role] = load(verified(Path(receipt['path']), receipt))
    k80, sheng = inputs.values()
    assert k80['sources'] == sheng['sources'] and k80['build_id'] == sheng['build_id']
    library = k80['retained_metallib']
    shader = verified(Path(library['path']), library)
    source = args.out.resolve()/'source'
    source.mkdir(parents=True)
    for record in k80['sources']:
        path = verified(Path(record['path']), record)
        shutil.copyfile(path, source/path.name)
    for name, filters in (('application.patch', ()), ('kernel.patch', ('--include=ZornScreenProbeSync401.h',))):
        patch = HERE/name
        subprocess.run(['git','apply','--whitespace=error',*filters,patch], cwd=source, check=True)
        subprocess.run(['git','apply','--reverse','--check',*filters,patch], cwd=source, check=True)
    builds = {}
    for role, arch in roles.items():
        location = source.parent/role
        subprocess.run([sys.executable,'-B',str(source/'build.py'),'--arch',arch,
                        '--metallib',str(shader),'--out',str(location)], check=True)
        builds[role] = pins(location/'build.json')
    a, b = (load(Path(pin['path'])) for pin in builds.values())
    assert a['build_id'] == b['build_id'] != previous['build_id']
    assert a['sources'] == b['sources'] and a['aligned_K80_schedule'] and not b['aligned_K80_schedule']
    summary = dict(status='scheduled_screen_probe_pair_linked', wire_version=3, build_id=a['build_id'],
                   builds=builds, baseline=pins(V3), K80_sync_version=401,
                   schedule_header=pins(source/'ZornScreenProbeSync401.h'),
                   patches=[pins(HERE/name) for name in ('application.patch','kernel.patch')],
                   installed=False, allow_boot=False, phone_access=False)
    (source.parent/'pair.json').write_text(json.dumps(summary,indent=2)+'\n')
    print(a['build_id'])


if __name__ == '__main__':
    main()
