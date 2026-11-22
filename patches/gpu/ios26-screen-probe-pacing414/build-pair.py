#!/usr/bin/env python3
"""Build both ScreenProbe roles with one bound pacing-telemetry format."""

import argparse
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO/'docs/evidence/k80-gpu-v401-screen-probe-sync-offline-2026-11-20.json'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    tools = runpy.run_path(str(HERE.with_name('ios26-screen-probe-window2')/'build-pair.py'))
    pin, verify, load, roles = (tools[name] for name in ('pin','verify','load','ROLES'))
    before = load(BASE)['synchronization']['ScreenProbe_v4_pair']
    pair = load(verify(Path(before['path']),before))
    inputs = {role:load(verify(Path(pair['builds'][role]['path']),pair['builds'][role])) for role in roles}
    k80, sheng = inputs.values()
    assert k80['sources']==sheng['sources'] and k80['build_id']==sheng['build_id']==pair['build_id']
    library = k80['retained_metallib']
    shader = verify(Path(library['path']),library)
    out = args.out.resolve()
    out.mkdir()
    source = out/'source'
    source.mkdir()
    for row in k80['sources']:
        path = verify(Path(row['path']),row)
        shutil.copyfile(path,source/path.name)
    patch = HERE/'application.patch'
    subprocess.run(['git','apply','--whitespace=error',patch],cwd=source,check=True)
    subprocess.run(['git','apply','--reverse','--check',patch],cwd=source,check=True)
    builds = {}
    for role, arch in roles.items():
        location = out/role
        subprocess.run([sys.executable,'-B',str(source/'build.py'),'--arch',arch,'--metallib',str(shader),
                        '--out',str(location)],check=True)
        builds[role] = pin(location/'build.json')
    a,b = (load(Path(row['path'])) for row in builds.values())
    assert a['sources']==b['sources'] and a['build_id']==b['build_id']!=pair['build_id']
    assert a['aligned_K80_schedule'] and not b['aligned_K80_schedule']
    result = dict(status='scheduled_screen_probe_pair_with_pacing_linked',wire_version=3,build_id=a['build_id'],
                  builds=builds,baseline=before,K80_sync_version=401,pacing_version=1,
                  schedule_header=pin(source/'ZornScreenProbeSync401.h'),patches=[pin(patch)],
                  installed=False,allow_boot=False,phone_access=False)
    (out/'pair.json').write_text(json.dumps(result,indent=2)+'\n')
    print(a['build_id'])


if __name__ == '__main__':
    main()
