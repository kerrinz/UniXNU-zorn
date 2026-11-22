#!/usr/bin/env python3
"""Exercise the native handoff gates with mocked time and bounded transfer outcomes."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
LEASE_FIXTURE = HERE.parents[2] / 'scripts/check-ios26-presenter-source-lease374.py'


def lease_fixture(text):
    code = runpy.run_path(str(LEASE_FIXTURE))['FIXTURE']
    writer = text.index('            [&] {\n                // Try once under the issuer.')
    writer_end = text.index('            [](MiniIOSurface *s)', writer)
    show = text.index('[&](ZornGen7PresentLease26 *gpuReadLease)')
    show_end = text.index('}, &phase349);', show) + 1
    before = text.index('const bool recorderReadsSource = ')
    before_end = text.index('#endif', before)
    after = next(line for line in text.splitlines() if 'gpuReadLease && recorderReadsSource' in line)
    code = code.replace('BEFORE_TRANSFER', text[before:before_end]).replace('AFTER_RECORD', after)
    code = code.replace('SHOW_CALLBACK', text[show:show_end])
    surface = '            [&](Surface *) { assert(registryHeld && !canSubmit()); return !acquireFails; },'
    assert code.count(surface) == 1
    code = code.replace(surface, text[writer:writer_end] + surface.replace('return !acquireFails;',
                                                                         '++cacheCalls; return !acquireFails;'))
    code = code.replace('    unsigned sourceReads =', '''    bool closed = false, expiresInShow = false, deferred = false;
    unsigned cacheCalls = 0;
    bool deferLiveSwap(uint64_t) const { return closed; }
    unsigned sourceReads =''')
    code = code.replace('ZornGen7PresentLease26 *gpuReadLease = nullptr)',
                        'ZornGen7PresentLease26 *gpuReadLease, bool *retry)')
    code = code.replace('        ++dequeued;', '''        if (expiresInShow) {
            *retry = true;
            writer.unlock();
            return true;
        }
        ++dequeued;''')
    slot = '    assert(refused.terminal && !refused.completed && !fb.dequeued && releases == 1 && canSubmit());'
    assert code.count(slot) == 1
    code = code.replace(slot, slot+'''
    for (bool expiresAfterCache : {false, true}) {
        Fixture retry;
        retry.closed = !expiresAfterCache;
        retry.expiresInShow = expiresAfterCache;
        const auto pending = retry.run();
        assert(!(pending.completed && !retry.stopped339 && !retry.deferred));
        assert(retry.deferred && retry.cacheCalls == unsigned(expiresAfterCache));
        assert(!retry.dequeued && !retry.sourceReads && !registryHeld && canSubmit());
        assert(retry.writer.try_lock());
        retry.writer.unlock();
        retry.closed = retry.expiresInShow = retry.deferred = false;
        const auto completed = retry.run();
        assert(completed.completed && completed.copied && retry.dequeued == 1 && retry.transfers == 1);
    }
''')
    return code


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    root = args.source.resolve()
    out = args.out.resolve()
    out.mkdir()
    native = root / 'MiniIOMobileFramebuffer.cpp'
    text = native.read_text()
    show = text.index('IOMobileFramebuffer::show(')
    prepare = text.index('    const auto retireQueueHead =', show)
    owner = text.index('        while (!s.buffers.uncertain()')
    guard = text.index('        if (deferLiveSwap(drawn)) return retryAfterRestore();', prepare)
    signature = text.index('        if (deferLiveSwap(mach_absolute_time())) return retryAfterRestore();', guard)
    transfer = text.index('wrotePixels = live->transfer(', signature)
    finish = text.index('        if (live->buffers.uncertain()) {', transfer)
    done = text.index('    fZornRuntimeCopied341 =', finish)
    endings = ('    uint8_t *target =', '    }, &session);', '\n', '\n')
    fragments = {'prepare': (prepare, endings[0]), 'observer': (owner, endings[1]),
                 'after-draw': (guard, endings[2]), 'after-signature': (signature, endings[3])}
    for name, (start, delimiter) in fragments.items():
        (out / f'{name}.inc').write_text(text[start:text.index(delimiter, start)] + '\n')
    start = text.index('bool IOMobileFramebuffer::deferLiveSwap(')
    (out / 'gate.inc').write_text(text[start:text.index('uint8_t *IOMobileFramebuffer::visiblePixels348()', start)])
    (out / 'finish.inc').write_text(text[finish:done].replace('        if (!wrotePixels) recorded = nullptr;\n', ''))
    assert text.index('deferred = deferLiveSwap(now);') < text.index('[](MiniIOSurface *s) { return houji26AcquireSurface')
    assert 'completed = outcome298.completed && !stopped339 && !deferred;' in text
    assert 'if (outcome298.readable && !stopped339 && !deferred)' in text
    assert text.index('retireQueueHead();', transfer) > finish
    fixture = out / 'lease.cpp'
    fixture.write_text(lease_fixture(text))
    results = {}
    for name, sanitizer in (('asan', 'address,undefined'), ('tsan', 'thread')):
        command = ['xcrun', 'clang++', '-O2', '-g', '-std=c++17', '-pthread', '-DZORN_IOS26=1',
                   '-I'+str(root), '-I'+str(out), '-fsanitize='+sanitizer, '-fno-sanitize-recover=all',
                   str(HERE / 'check.cpp'), '-o', str(out / name)]
        subprocess.run(command, check=True, timeout=30)
        output = subprocess.check_output([out / name], text=True, timeout=30).strip()
        lease_command = command[:-3] + [str(fixture), '-o', str(out / f'{name}-lease')]
        subprocess.run(lease_command, check=True, timeout=30)
        subprocess.run([out / f'{name}-lease'], check=True, timeout=30)
        results[name] = dict(command=command, output=output, lease_command=lease_command)
    (out / 'result.json').write_text(json.dumps(dict(passed=True, checks=results, mocked_time_and_transfer=True,
        source_sha256=hashlib.sha256(native.read_bytes()).hexdigest(), phone_access=False), indent=2)+'\n')
    print(results['asan']['output'])


if __name__ == '__main__':
    main()
