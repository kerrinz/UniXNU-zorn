#!/usr/bin/env python3
"""Verify ScreenProbe's XNU startup registration using compiler and linker metadata."""

import argparse
import json
from pathlib import Path
import re
import subprocess

OID = 'sysctl__kern_zorn_screenprobe_window'
STARTUP = '__startup_SYSCTL_entry_sysctl__kern__zorn_screenprobe_window'
HANDLER = 'zorn26_screen_probe_window450'


def symbols(path):
    return subprocess.check_output(['xcrun', 'nm', '-m', path], text=True)


def startup_present(text):
    return any('__BOOTDATA,__init_entry_set' in line and line.endswith('_' + STARTUP)
               for line in text.splitlines())


def preprocess(recipe_path):
    recipe = json.loads(recipe_path.read_bytes())
    args = recipe['arguments'][:]
    for flag in ('-o', '-MF', '-MT', '-MQ'):
        while flag in args:
            i = args.index(flag)
            del args[i:i + 2]
    args = [arg for arg in args if arg not in ('-MD', '-MMD', '-MP')]
    args[args.index('-c')] = '-E'
    return subprocess.check_output(args, cwd=recipe['cwd'], text=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('prior', type=Path)
    parser.add_argument('candidate', type=Path)
    args = parser.parse_args()
    prior, = args.prior.glob('objects/*-ZornUiSceneService269.o')
    register, = args.candidate.glob('objects/*-kern_newsysctl.o')
    scene, = args.candidate.glob('objects/*-ZornUiSceneService269.o')
    late_scene = symbols(prior)
    assert re.search(r'\(__DATA,__data\).*_' + OID + '$', late_scene, re.MULTILINE)
    assert not startup_present(late_scene)
    assert not re.search(r'_' + OID + '$', symbols(scene), re.MULTILINE)
    assert startup_present(symbols(register))

    expansion = preprocess(register.with_name(register.name + '.command.json'))
    declaration, = (line for line in expansion.splitlines() if STARTUP in line)
    assert all(term in declaration for term in (
        '.subsystem = STARTUP_SUB_SYSCTL', '.rank = STARTUP_RANK_SECOND',
        '))sysctl_register_oid_early', '.arg = &' + OID,
        '.oid_handler = ' + HANDLER, '0x80000000 | 0x00800000',
    ))
    release = json.loads((args.candidate / 'verified-offline.json').read_bytes())
    kernel = Path(release['artifact']).parent / 'kernel/kernel.macho'
    linked = symbols(kernel)
    assert startup_present(linked)
    assert re.search(r'\(__TEXT_EXEC,__text\).*_' + HANDLER + '$', linked, re.MULTILINE)
    print(json.dumps(dict(previous_object_has_unregistered_oid=True, core_early_registration=True,
                          linked_init_entry=True, readonly_handler_linked=True,
                          boot_tag=release['boot_tag'], kernel_sha256=release['kernel_sha256'])))


if __name__ == '__main__':
    main()
