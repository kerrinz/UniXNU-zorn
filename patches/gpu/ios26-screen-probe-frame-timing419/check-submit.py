#!/usr/bin/env python3
"""Run the v7 submission against actual Mac Metal and a controlled drawable."""
import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent


def replace(source, changes):
    for old, new in changes.items():
        if source.count(old) != 1:
            raise ValueError(f'Unexpected host fixture input: {old}')
        source = source.replace(old, new)
    return source


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pair', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    prior = HERE.with_name('ios26-screen-probe-slot415')
    ledger_source = (args.pair.parent/'source/ScreenProbe.mm').read_text()
    ledger_start = ledger_source.index('struct FrameTiming {')
    ledger_end = ledger_source.index('\n}\n', ledger_start)
    fixture_path = args.out.resolve().with_name('check-frame-timing.mm')
    fixture = replace((prior/'check-submit.mm').read_text(), {
        '#include <cassert>': '#include <cassert>\n#include <cmath>',
        '@property(nonatomic, strong) id<MTLTexture> texture;':
            '@property(nonatomic, strong) id<MTLTexture> texture;\n'
            '@property(nonatomic, copy) MTLDrawablePresentedHandler listener;\n'
            '@property(nonatomic) CFTimeInterval presentedTime;',
        'assert(handler != nil);  // There is no presented callback on the offscreen texture.':
            'assert(handler != nil);\n    self.listener = handler;',
        '''struct FrameLedger {
    dispatch_semaphore_t slots = dispatch_semaphore_create(2);
    std::atomic<unsigned> complete{0}, presented{0}, failed{0};
    std::atomic<bool> endPresented{false};
};''': ledger_source[ledger_start:ledger_end],
        '!probe->_ledger->complete.load());':
            '!probe->_ledger->frames[6].completedUs.load() && !probe->_ledger->frames[6].submittedUs);',
        'probe->_ledger->complete.load() != 1': 'probe->_ledger->frames[6].completedUs.load() != 52000000',
        'Metal status=%lu completed=%u failed=%u detail=%s': 'Metal status=%lu completed_us=%llu failed=%u detail=%s',
        '(unsigned long)queue.latest.real.status, probe->_ledger->complete.load(),':
            '(unsigned long)queue.latest.real.status, (unsigned long long)probe->_ledger->frames[6].completedUs.load(),',
        'probe->_ledger->complete.load() == 1': 'probe->_ledger->frames[6].completedUs.load() == 52000000',
        'assert(!probe->_ledger->presented.load() && !probe->_ledger->failed.load());':
            '''const auto &frame = probe->_ledger->frames[6];
        assert(frame.submittedUs == 52000000 && !frame.presentedUs.load() && !probe->_ledger->failed.load());
        for (auto invalid : {0.0, 53.0, NAN + 0.0}) {
            drawable.presentedTime = invalid;
            drawable.listener((id<MTLDrawable>)drawable);
            assert(frame.presentedUs.load() == 0);
        }
        drawable.presentedTime = fixtureTime = 52.125;
        drawable.listener((id<MTLDrawable>)drawable);
        assert(frame.presentedUs.load() == 52125000);
        for (unsigned index : {0u, 5u, 7u, ScreenProbe::MaxFrame - 1})
            assert(!probe->_ledger->frames[index].submittedUs && !probe->_ledger->frames[index].completedUs.load()
                   && !probe->_ledger->frames[index].presentedUs.load());''',
        'actual offscreen GPU completion on %s': 'per-frame GPU completion and controlled drawable callback on %s',
    })
    fixture_path.write_text(fixture)
    driver = replace((prior/'check-submit.py').read_text(), {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(prior)!r})',
        "str(HERE/'check-submit.mm')": repr(str(fixture_path)),
        "app_branches=6,": "app_branches=6, per_frame_commit_and_complete=True, drawable_timestamp_controls=4,",
    })
    with TemporaryDirectory(prefix='screen-probe-frame-test-') as work:
        replay = Path(work)/'check.py'
        replay.write_text(driver)
        subprocess.run([sys.executable,'-B',str(replay),'--pair',str(args.pair),'--out',str(args.out)],check=True)


if __name__ == '__main__':
    main()
