#!/usr/bin/env python3
"""Exercise the kernel probe with CommonCrypto and a two-chunk host fixture."""
import hashlib
from pathlib import Path
import runpy
import subprocess
import tempfile

here = Path(__file__).resolve().parent
api = runpy.run_path(str(here / 'prepare-session-read.py'))
fixture = bytes(range(230))
record = dict(retained=dict(path=api['NAME'], present=True, bytes=len(fixture),
                            sha256=hashlib.sha256(fixture).hexdigest()), initial=dict(sha256='0' * 64))
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    sha = work / 'libkern/crypto/sha2.h'
    sha.parent.mkdir(parents=True)
    sha.write_text('#include <CommonCrypto/CommonDigest.h>\n#define SHA256_CTX CC_SHA256_CTX\n'
                   '#define SHA256_Init CC_SHA256_Init\n#define SHA256_Update CC_SHA256_Update\n'
                   '#define SHA256_Final CC_SHA256_Final\n#define SHA256_DIGEST_LENGTH CC_SHA256_DIGEST_LENGTH\n')
    (work / 'ZornSessionReadInput26.h').write_text(api['header'](record))
    binary = work / 'check'
    subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-deprecated-declarations',
                    '-I', work, here / 'check-session-read.c', '-o', binary], check=True)
    subprocess.run([binary], check=True)
print('PASS stock actors, domain, partial read, incorrect bytes, copy failure and matching digest')
