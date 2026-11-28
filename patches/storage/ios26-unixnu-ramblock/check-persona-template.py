#!/usr/bin/env python3
"""Run the actual kernel include with host file I/O, faults and ASan/UBSan."""
import copy
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
api = runpy.run_path(str(HERE/'prepare-persona-template.py'))
record = dict(before_hex=api['empty_bytes']().hex(), before_sha256=api['EMPTY_SHA256'],
              path=api['PATH'], backup=api['BACKUP'])
for key, value in (('before_hex', '00'), ('path', '/private/var/keybags/systembag.kb'),
                   ('backup', '/tmp/persona.kb'), ('before_sha256', '0'*64)):
    bad = copy.deepcopy(record)
    bad[key] = value
    try:
        api['header'](bad)
    except ValueError:
        pass
    else:
        raise AssertionError('Invalid template policy accepted')

with tempfile.TemporaryDirectory(prefix='zorn-persona-template-') as directory:
    out = Path(directory)
    (out/'ZornStockPersonaTemplateInput26.h').write_text(api['header'](record))
    (out/'ZornStockPersonaTemplate26.inc').write_bytes((HERE/'ZornStockPersonaTemplate26.inc').read_bytes())
    source = out/'test.c'
    source.write_bytes((HERE/'check-persona-template.c.in').read_bytes())
    subprocess.run(['cc', '-iquote', str(HERE), '-std=c11', '-D_DARWIN_C_SOURCE', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                    str(source), '-o', str(out/'test')], check=True)
    (out/'files').mkdir()
    subprocess.run([str(out/'test'), str(out/'files')], check=True)
