"""Exact K80 root defaults using the official UniXNU boot-argument fallback."""
from pathlib import Path
import hashlib
import json
import subprocess

HERE = Path(__file__).resolve().parent
TOKENS = ('houji_native_root=1', 'zorn26_root=1', 'zorn26_installed_root_trial=1')
ARGUMENTS = ' '.join(TOKENS)
SOURCE_SHA256 = 'd1e3aba9f4e36ae257b1c034be43aa7b0f5d132be9b10ea615c59b25fde47abf'


def patch_source(original, target):
    if hashlib.sha256(original.read_bytes()).hexdigest() != SOURCE_SHA256:
        raise ValueError('The selected native bootargs source changed')
    patch = HERE / 'native-builtin-bootargs.patch'
    origin = json.loads(patch.with_suffix('.json').read_text())
    if hashlib.sha256(patch.read_bytes()).hexdigest() != origin['selected_hunk_sha256']:
        raise ValueError('The official bootargs patch changed')
    if target.exists():
        raise ValueError('Refuse to overwrite generated bootargs source')
    subprocess.run(['/usr/bin/patch', '--batch', '--forward', '-i', str(patch),
                    '-o', str(target), str(original)], check=True, capture_output=True, text=True)
    body = target.read_text()
    empty = '__attribute__((weak)) char PE_builtin_boot_args[] = "";'
    if body.count(empty) != 1:
        raise ValueError('The official default argument declaration differs')
    target.write_text(body.replace(empty,
        '__attribute__((weak)) char PE_builtin_boot_args[] = "' + ARGUMENTS + '";'))


def compact(arguments):
    """Only omit exact defaults, preserving ordering and every other token."""
    tokens = arguments.split()
    for expected in TOKENS:
        key = expected.partition('=')[0]
        values = [token for token in tokens if token.partition('=')[0] == key]
        if values != [expected]:
            raise ValueError('The reviewed board root argument differs: ' + key)
    return ' '.join(token for token in tokens if token not in TOKENS)


def validate(record, binary, arguments):
    if record.get('arguments') != ARGUMENTS:
        raise ValueError('Unexpected built-in board arguments')
    for key in ('source', 'patch', 'origin', 'implementation'):
        item = record[key]
        path = Path(item['path'])
        if path.resolve() != path or hashlib.sha256(path.read_bytes()).hexdigest() != item['sha256']:
            raise ValueError('Built-in argument input changed: ' + key)
    if binary.count(ARGUMENTS.encode() + b'\0') != 1:
        raise ValueError('Expected the exact board defaults in the linked kernel')
    keys = {token.partition('=')[0] for token in TOKENS}
    if any(token.partition('=')[0] in keys for token in arguments.split()):
        raise ValueError('Candidate menu unexpectedly overrides a fixed board default')
