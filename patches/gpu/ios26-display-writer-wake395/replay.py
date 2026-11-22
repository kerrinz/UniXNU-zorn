#!/usr/bin/env python3
"""Rebase the checked framebuffer recipe from the inherited display object."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
ORIGINAL_SHA256 = '248bf4d653d57c9b98bf78336b853a0421bb4eaf6eea697127784058afc76634'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    args = parser.parse_args()
    original = HERE.with_name('ios26-flat-prefix389') / 'replay.py'
    template = original.read_bytes()
    if hashlib.sha256(template).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained framebuffer recipe differs from the reviewed input')

    # The linkage and packaging logic remain in the hash-checked replay. Only
    # the source root binding changes because v394 retained the v393 object.
    edits = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original.parent)!r})',
        """    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])""":
            """    for name in sorted(changed - {f'{DISPLAY}.cpp'}):
        exact(source / name, before['changed_sources'][name]['after'])
    assert baseline['version'] == 394
    build = read(pinned('source_manifest'))
    refresh = build['framebuffer_compile_recipe']
    prior_recipe = exact(Path(refresh['path']), refresh['sha256'])
    assert prior_recipe == Path(before['refresh_compile_recipe'])
    prior_object = prior_recipe.with_name(prior_recipe.name.removesuffix('.command.json'))
    assert str(prior_object) in parent['link_objects']
    prior_dep = prior_object.with_suffix('.d')
    prior_inputs = {Path(word) for word in prior_dep.read_text().split()}
    prior_cpp, = [p for p in prior_inputs if p.name == f'{DISPLAY}.cpp']
    prior_build = read(pinned('baseline'))
    prior_map = prior_build['source_binding']
    prior_hashes = read(exact(Path(prior_map['path']), prior_map['sha256']))['changed_sources']
    exact(prior_cpp, prior_hashes[prior_cpp.name]['after'])
    inherited = {}
    for old in sorted(p for p in prior_inputs if p.is_relative_to(prior_cpp.parent)):
        relative = old.relative_to(prior_cpp.parent)
        digest = sha(old)
        exact(source / relative, digest)
        if old != prior_cpp:
            exact(staged / relative, digest)
        inherited[str(old)] = digest
    write(home / 'inherited-display-inputs.json', dict(
        previous_object=str(prior_object), previous_depfile=str(prior_dep),
        current_unit=str(staged / prior_cpp.name), inherited_inputs=inherited))""",
        """    def relocate(text):
        return text.replace(str(source), str(staged))

    def compile_object(path):""":
            """    def compile_object(path):
        def relocate(text):
            text = text.replace(str(source), str(staged))
            if path == prior_object:
                text = text.replace(str(prior_cpp.parent), str(staged))
            return text
""",
    }
    command = template.decode()
    for old, new in edits.items():
        if command.count(old) != 1:
            raise ValueError('An expected edit point in the framebuffer recipe differs')
        command = command.replace(old, new)
    with TemporaryDirectory(prefix='zorn-writer-wake-') as scratch:
        replay = Path(scratch) / 'replay.py'
        replay.write_text(command)
        subprocess.run([sys.executable, '-B', str(replay), str(args.project.resolve()),
                        '--label', 'v395-display-writer-wake', '--baseline',
                        str(REPO / 'docs/evidence/k80-gpu-v394-present-fence-snapshot-offline-2026-11-20.json'),
                        '--patch', str(HERE / 'candidate.patch')], check=True)


if __name__ == '__main__':
    main()
