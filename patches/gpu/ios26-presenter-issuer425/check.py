#!/usr/bin/env python3
"""Exercise the native K80 issuer admission and presenter fence capture with host locks."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('parent', type=Path)
    parser.add_argument('source', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    args.out.mkdir()
    old, new = (p/'ZornGen7HostRing26.cpp' for p in (args.parent/'source', args.source))
    original, candidate = (p.read_text() for p in (old,new))
    def section(code, first, last):
        at = code.index(first)
        return code[at:code.index(last,at)]
    first = '    // Do not inspect still-being-constructed VM/submit state.'
    last = '    presentationTail245=tail;'
    assert section(original,first,last)==section(candidate,first,last)
    for filename, fragment in (
        ('issuer.inc',section(candidate,'    void lockIssuer()','    bool issuerHeld()')),
        ('presenter.inc',section(candidate,'IOReturn ZornGen7HostRing26::bindPresentationOwner()',
                                 'uint64_t ZornGen7HostRing26::awaitApplicationFenceIrq299(')),
    ):
        (args.out/filename).write_text(fragment)
    results = {}
    for name, sanitizer in [('address','address,undefined'),('thread','thread')]:
        exe = (args.out/name).resolve()
        command=['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror',
                 '-fsanitize='+sanitizer,'-fno-sanitize-recover=all','-I'+str(args.out.resolve()),
                 '-I'+str(args.source.resolve()),str(HERE/'check.cpp'),'-o',str(exe)]
        subprocess.run(command,check=True,timeout=30)
        message = subprocess.check_output([str(exe)],text=True,timeout=20).strip()
        results[name] = dict(command=command,stdout=message)
        print(message)
    record = dict(passed=True,checks=results,source_sha256=hashlib.sha256(new.read_bytes()).hexdigest(),
                  locked_fence_and_lifecycle_checks_identical=True,phone_access=False,physical_screen_fps=None)
    (args.out/'result.json').write_text(json.dumps(record,indent=2)+'\n')


if __name__=='__main__':
    main()
