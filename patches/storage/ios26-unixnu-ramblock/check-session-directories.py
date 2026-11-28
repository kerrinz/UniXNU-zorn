#!/usr/bin/env python3
"""Exercise the actual directory-preparation include using host filesystem I/O."""
from pathlib import Path
import ast
import hashlib
import json
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
origin = json.loads((HERE / 'session-directories.json').read_text())
reference = HERE.parents[3] / 'UniXNU' / origin['path']
assert hashlib.sha256(reference.read_bytes()).hexdigest() == origin['sha256']
node = next(n for n in ast.parse(reference.read_text()).body if isinstance(n, ast.Assign)
            and any(isinstance(t, ast.Name) and t.id == 'DIRECTORIES' for t in n.targets))
upstream = ast.literal_eval(node.value)
source = (HERE / 'ZornSessionDirectories26.inc').read_text()
created = re.findall(r'\{"/private/var/([^"]+)", true\}', source)
assert created == origin['selected_missing_directories']
assert set(created) <= set(upstream)
with tempfile.TemporaryDirectory(prefix='zorn-session-dirs-') as name:
    out = Path(name)
    (out / 'ZornSessionDirectories26.inc').write_text(source)
    (out / 'check.c').write_bytes((HERE / 'check-session-directories.c.in').read_bytes())
    for flags in ([], ['-DZORN_RETAINED_APFS_DATA=1']):
        subprocess.run(['cc', '-iquote', str(HERE), '-std=c11', '-D_DARWIN_C_SOURCE',
                        '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                        '-fno-omit-frame-pointer', *flags, str(out / 'check.c'),
                        '-o', str(out / 'check')], check=True)
        subprocess.run([str(out / 'check'), str(out)], check=True)
