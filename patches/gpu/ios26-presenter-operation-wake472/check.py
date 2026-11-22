#!/usr/bin/env python3
"""Exercise the linked presenter's app-operation wake using the v425 host fixture."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
FIXTURE = HERE.with_name('ios26-presenter-issuer425') / 'check.cpp'


def between(text, first, last):
    start = text.index(first)
    return text[start:text.index(last, start)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('parent', type=Path)
    parser.add_argument('source', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    args.out.mkdir()
    source = args.source/'ZornGen7HostRing26.cpp'
    previous = args.parent/'source'/source.name
    original, native = previous.read_text(), source.read_text()
    first, last = '    const uint32_t tail=s.native.lastSubmitted();', 'void ZornGen7HostRing26::endPresentation()'
    assert between(original, first, last) == between(native, first, last)
    for filename, start, stop in (
        ('issuer.inc', '    void lockIssuer()', '    bool issuerHeld()'),
        ('presenter.inc', 'IOReturn ZornGen7HostRing26::bindPresentationOwner()',
         'uint64_t ZornGen7HostRing26::awaitApplicationFenceIrq299('),
    ):
        (args.out/filename).write_text(between(native, start, stop))

    fixture = FIXTURE.read_text()
    field = '    bool presentationIssuerContended425=false;'
    begin = '    assert(owner.beginPresentation(10)==-1);'
    assert fixture.count(field) == fixture.count(begin) == 1
    fixture = fixture.replace(field, field+'\n    bool presentationWaitingForApp472 = false;')
    fixture = fixture.replace(begin, '''
    const auto unobserved = presentationWake384.snapshot();
    issuer.lockIssuer();
    issuer.appOperationPending = true;
    issuer.unlockIssuer();
    issuer.lockIssuer();
    issuer.appOperationPending = false;
    issuer.unlockIssuer();
    assert(presentationWake384.snapshot() == unobserved);

    issuer.lockIssuer();
    issuer.appOperationPending = true;
    issuer.runtimeVm.pending = true;
    issuer.unlockIssuer();
    assert(owner.beginPresentation(9) == 0 && issuer.presentationWaitingForApp472);

    const auto waiting = presentationWake384.snapshot();
    issuer.lockIssuer();
    issuer.unlockIssuer();
    assert(presentationWake384.snapshot() == waiting);
    issuer.lockIssuer();
    issuer.appOperationPending = false;
    issuer.unlockIssuer();
    assert(presentationWake384.snapshot() == waiting + 1);
    assert(!issuer.presentationWaitingForApp472 && owner.beginPresentation(9) == 0);

    // A wake alone cannot grant a lease while real resources remain pending.
    issuer.lockIssuer();
    issuer.runtimeVm.pending = false;
    issuer.unlockIssuer();
    assert(presentationWake384.snapshot() == waiting + 1);
    assert(owner.beginPresentation(9) == 2);
    owner.endPresentation();
''' + begin)
    fixture = fixture.replace('retirement and failure");',
                              'retirement, failure, and pending app operation wake");')
    program = args.out/'check.cpp'
    program.write_text(fixture)
    results = {}
    for name, sanitizer in [('address','address,undefined'),('thread','thread')]:
        executable = (args.out/name).resolve()
        command = ['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror',
                   '-fsanitize='+sanitizer,'-fno-sanitize-recover=all',
                   '-I'+str(args.source.resolve()),str(program),'-o',str(executable)]
        subprocess.run(command, check=True, timeout=30)
        message = subprocess.check_output([executable], text=True, timeout=20).strip()
        results[name] = dict(command=command, stdout=message)
        print(message)
    report = dict(passed=True, checks=results,
                  source_sha256=hashlib.sha256(source.read_bytes()).hexdigest(),
                  base_fixture_sha256=hashlib.sha256(FIXTURE.read_bytes()).hexdigest(),
                  locked_fence_and_lifecycle_checks_identical=True)
    (args.out/'result.json').write_text(json.dumps(report,indent=2)+'\n')


if __name__ == '__main__':
    main()
