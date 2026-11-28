#!/usr/bin/env python3
"""Exercise the actual passive directory observer with concurrent host callers."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir()
    here = Path(__file__).resolve().parent
    impl = here/'ZornAppEnumeration26.inc'
    source = out/'check.c'
    source.write_text((here/'check-enumeration.c.in').read_text().replace(
        '@IMPLEMENTATION@', impl.read_text()))
    command = ['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror',
               '-fsanitize=address,undefined', '-pthread', str(source), '-o', str(out/'check')]
    subprocess.run(command, check=True)
    result = subprocess.run([str(out/'check')], check=True, capture_output=True, text=True)
    record = dict(command=command, implementation=str(impl),
                  implementation_sha256=hashlib.sha256(impl.read_bytes()).hexdigest(),
                  returncode=result.returncode, stdout=result.stdout, stderr=result.stderr)
    (out/'result.json').write_text(json.dumps(record, indent=2) + '\n')
    print(result.stdout, end='')


if __name__ == '__main__':
    main()
