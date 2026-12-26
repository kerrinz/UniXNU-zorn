#!/usr/bin/env python3
"""Compile ZornCdcConsole27.c against the active xnu-12377 compile recipe."""
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path.cwd()
DEVICE = Path(os.environ.get('UNIXNU_DEVICE') or json.loads((ROOT.parents[1] / 'state.json').read_text())['device']).resolve()
OUT = ROOT / 'build/zorn-cdc27'
OUT.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(ROOT / 'scripts'))
from kernel_target import TRIPLE, check_object

recipe = ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/osfmk/DEVELOPMENT/startup.o.json'
record = json.loads(recipe.read_text().strip().rstrip(','))
source = DEVICE / 'native/serial/ZornCdcConsole27.c'
destination = OUT / 'ZornCdcConsole27.o'

arguments = record['arguments']
command = []
index = 0
replaced = False
while index < len(arguments):
    value = arguments[index]
    if value == record['file']:
        command.append(str(source))
        replaced = True
    elif value == '-o':
        command.extend(['-o', str(destination)])
        index += 1
    elif value in ('-MF', '-MT', '-MQ', '-MJ'):
        index += 1
    elif value in ('-MD', '-MMD', '-MP'):
        pass
    elif value == '-Xclang' and arguments[index + 1].startswith('-W'):
        index += 1
    elif not value.startswith('-W'):
        command.append(value)
    index += 1

if not replaced:
    raise SystemExit('Kernel compile record does not contain its source file argument')

command.extend([
    '-I', str(DEVICE / 'native/ios26'),
    '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
    '-mgeneral-regs-only',
])
(OUT / 'compile-command.json').write_text(json.dumps(command, indent=2) + '\n')
result = subprocess.run(command, cwd=record['directory'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
(OUT / 'compile.log').write_text(result.stdout)
if result.returncode:
    raise SystemExit(result.stdout[-3500:])
check_object(destination.read_bytes(), 'ZornCdcConsole27')

archive = OUT / 'libZornCdc27.a'
archive.unlink(missing_ok=True)
subprocess.run(['xcrun', 'ar', 'rcs', str(archive), str(destination)], check=True)
print(f'ZornCdcConsole27: -Werror build and {TRIPLE} object audit passed ({archive})')
