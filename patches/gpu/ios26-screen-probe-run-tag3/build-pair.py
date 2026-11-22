#!/usr/bin/env python3
"""Build the two ScreenProbe ABIs and their tagged archive tools."""
import argparse
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import sys


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
PRIOR = HERE.with_name('ios26-screen-probe-window2')
V2 = REPO / 'docs/evidence/k80-metal-screen-probe-window-v2-offline-2026-11-20.json'


def apply_patch(directory, patch):
    subprocess.run(['git', 'apply', '--whitespace=error', patch], cwd=directory, check=True)
    subprocess.run(['git', 'apply', '--reverse', '--check', patch], cwd=directory, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    helpers = runpy.run_path(str(PRIOR / 'build-pair.py'))
    pin, verify, load, roles = (helpers[key] for key in ('pin', 'verify', 'load', 'ROLES'))
    baseline = load(V2)
    retained = {}
    for role in roles:
        entry = baseline['app_builds'][role]['receipt']
        retained[role] = load(verify(Path(entry['path']), entry))
    k80, reference = retained.values()
    assert k80['sources'] == reference['sources']
    shader = k80['retained_metallib']
    verify(Path(shader['path']), shader)

    out = args.out.resolve()
    out.mkdir()
    source, video = out / 'source', out / 'video'
    source.mkdir()
    video.mkdir()
    for ref in [*k80['sources'], baseline['mac_offscreen']['render_source']]:
        path = verify(Path(ref['path']), ref)
        shutil.copyfile(path, source / path.name)
    for ref in (baseline['replay']['decoder'], baseline['replay']['inspector']):
        path = verify(Path(ref['path']), ref)
        shutil.copyfile(path, video / path.name)
    shutil.copyfile(HERE / 'inspect-run.py', video / 'inspect-run.py')
    apply_patch(source, HERE / 'candidate.patch')
    apply_patch(video, HERE / 'video.patch')

    builds = {}
    for role, architecture in roles.items():
        subprocess.run([sys.executable, '-B', str(source / 'build.py'), '--arch', architecture,
                        '--metallib', shader['path'], '--out', str(out / role)], check=True)
        builds[role] = pin(out / role / 'build.json')
    a, b = (load(Path(ref['path'])) for ref in builds.values())
    assert a['build_id'] == b['build_id'] != baseline['build_id'] and a['sources'] == b['sources']

    host = out / 'check-render'
    command = ['xcrun', '--sdk', 'macosx', 'clang++', '-std=c++17', '-fobjc-arc', '-O2', '-Wall',
               '-Wextra', '-Werror', '-framework', 'Metal', '-framework', 'Foundation',
               str(source / 'check-render.mm'), '-o', str(host)]
    subprocess.run(command, check=True)
    receipt = dict(status='tagged-pair-linked', wire_version=3, build_id=a['build_id'], builds=builds,
                   baseline=pin(V2), program_patch=pin(HERE / 'candidate.patch'),
                   video_patch=pin(HERE / 'video.patch'), recipe=pin(Path(__file__)),
                   video_tools={path.name: pin(path) for path in sorted(video.glob('*.py'))},
                   host_renderer=dict(source=pin(source / 'check-render.mm'), command=command, binary=pin(host)),
                   installed=False, allow_boot=False, phone_access=False)
    (out / 'pair.json').write_text(json.dumps(receipt, indent=2) + '\n')
    print(a['build_id'])


if __name__ == '__main__':
    main()
