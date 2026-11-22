#!/usr/bin/env python3
"""Exercise the native early DSI encoder and the CDC decoder against v366 timings."""
import argparse
import base64
import copy
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys


FIXTURE = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include "ZornEarlyDsiTiming381.h"
#include "ZornJournalWire248.h"

namespace D = ZornEarlyDsiTiming381;
using D::format;

int main()
{
    uint32_t expected[D::Words]{}, trace[D::Trace::Words]{}, phase[D::Phase::Words]{};
    for (unsigned i = 0; i < D::CompletionOffsets; ++i)
        assert(std::scanf("%u", &expected[i]) == 1);
    for (unsigned i = 0; i < expected[D::Completed]; ++i) {
        assert(std::scanf("%u", &expected[D::CompletionOffsets+i]) == 1);
        trace[D::Trace::Frames + i * D::Trace::FrameWords + 2] =
            expected[D::StartUs] + expected[D::CompletionOffsets+i];
    }
    trace[D::Trace::Status] = expected[D::Status];
    trace[D::Trace::Retain] = expected[D::Retain];
    trace[D::Trace::StartUs] = expected[D::StartUs];
    trace[D::Trace::StopUs] = expected[D::StopUs];
    trace[D::Trace::Attempts] = expected[D::Attempts];
    trace[D::Trace::Completed] = expected[D::Completed];
    trace[D::Trace::Refused] = expected[D::Refused];
    trace[D::Trace::CapReached] = expected[D::CapReached];
    trace[D::Trace::EntryPhase] = expected[D::EntryPhase];
    trace[D::Trace::RestorePhase] = expected[D::RestorePhase];
    trace[D::Trace::FinalConfig] = expected[D::FinalConfig];
    phase[D::Phase::SampledRgbChanged] = expected[D::ChangedMask];
    phase[D::Phase::PriorDsiWaitAttempts] = expected[D::PriorWaits];
    phase[D::Phase::PriorDsiWaitIdle] = expected[D::PriorIdle];
    phase[D::Phase::PriorDsiWaitMaxUs] = expected[D::PriorMaxUs];
    uint32_t out[D::Words]{};
    assert(D::snapshot(out, expected[D::CadenceTE], trace, phase));
    assert(!std::memcmp(out, expected, sizeof(out)));
    char display[D::MaxBytes + 1];
    unsigned displayBytes = format(display, out, zorn26_base64_encode);
    assert(displayBytes == std::strlen(display));
    std::puts(display);

    const unsigned saved = trace[D::Trace::Status];
    trace[D::Trace::Status] = D::Trace::Active;
    assert(!D::snapshot(out, 1, trace, phase));
    trace[D::Trace::Status] = saved;
    trace[D::Trace::Completed] = D::Trace::MaxFlips + 1;
    assert(!D::snapshot(out, 1, trace, phase));
    trace[D::Trace::Completed] = 1;
    trace[D::Trace::Frames + 2] = trace[D::Trace::StartUs];
    assert(!D::snapshot(out, 1, trace, phase));
    out[D::Completed] = D::Trace::MaxFlips;
    displayBytes = format(display, out, zorn26_base64_encode);
    assert(displayBytes == D::MaxBytes && display[displayBytes] == 0);

    constexpr char touch[] = ",ts371=00000001/00000000/00000000/00000000/00000000/00000000/00000000";
    constexpr unsigned touchBytes = sizeof(touch) - 1;
    char line[3072];
    const auto test = [&](unsigned size, unsigned cap, bool displayFits, bool touchFits) {
        std::memset(line, 'x', sizeof(line));
        std::memcpy(line + size - 2, "\r\n", 3);
        uint32_t cursor = 0;
        unsigned samples = 0;
        auto sample = [&](uint32_t off, void *bytes, uint32_t capacity, ZornJournalSnapshot248 *result) {
            assert(off == 0 && capacity);
            ++samples;
            result->bytes = capacity;
            std::memset(bytes, 0, capacity);
            return true;
        };
        const auto result = D::append(line, cap, size, display, displayBytes, touch, touchBytes,
            [&](unsigned limit) {
                return zorn_journal_append248(line, limit, size, cursor, sample, zorn26_base64_encode);
            });
        assert(result == std::strlen(line) && result < cap);
        assert(!std::memcmp(line + result - 2, "\r\n", 3));
        assert(samples == 1 && cursor > 0);
        assert(bool(std::strstr(line, ",ds381=")) == displayFits);
        assert(bool(std::strstr(line, ",ts371=")) == touchFits);
        if (displayFits && touchFits)
            assert(std::strstr(line, ",ds381=") < std::strstr(line, ",ts371="));
    };
    test(1600, 3072, true, true);
    test(750, 1024, false, true);
    test(830, 1024, false, false);
}
'''


def pinned(pin):
    path = Path(pin['path'])
    data = path.read_bytes()
    assert hashlib.sha256(data).hexdigest() == pin['sha256']
    return data


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--source', type=Path, required=True)
    ap.add_argument('--out', type=Path, required=True)
    args = ap.parse_args()
    args.out.mkdir()
    repo = Path(__file__).resolve().parents[3]
    sys.path.insert(0, str(repo/'scripts'))
    from inspect_ios26_early_dsi381 import FIELD, decode, inspect

    data = json.loads((repo/'docs/evidence/k80-gpu-v366-early-scanout-cdc-device-2026-11-19.json').read_text())
    pins = data['capture']
    archive = pinned(pins['serial'])
    full = json.loads(pinned(pins['analysis']))
    scan = full['live_scanout']
    idle = scan['writer_gate']['prior_DSI_idle_wait']
    mask = sum(int(f['sampled_RGB_changed']) << i for i, f in enumerate(scan['frames']))
    words = [2, scan['status'], scan['retain'], scan['start_us'], scan['stop_us'],
             scan['attempts'], scan['completed'], scan['refused'], scan['cap_reached'], mask,
             scan['entry_phase'], scan['restore_phase'], scan['final_config'],
             idle['attempts'], idle['reached_idle'], idle['max_elapsed_us']]
    offsets = [f['completed_us'] - scan['start_us'] for f in scan['frames']]
    ufs = (args.source/'ZornUfsOwner26.cpp').read_text()
    begin = ufs.index('static void zorn26_base64_encode(')
    end = ufs.index('#include "ZornJournalWire248.h"', begin)
    fixture = args.out/'fixture.cpp'
    fixture.write_text(ufs[begin:end].join(('#include <stdint.h>\n', FIXTURE)))
    binary = (args.out/'fixture').resolve()
    command = ['xcrun', 'clang++', '-g', '-std=c++17', '-fsanitize=address,undefined',
               '-fno-sanitize-recover=all', '-I'+str(args.source.resolve()), str(fixture), '-o', str(binary)]
    subprocess.run(command, check=True)
    completed = subprocess.run([binary], input=' '.join(map(str, words + offsets)).encode(),
                               check=True, capture_output=True)
    suffix = completed.stdout.rstrip(b'\n')
    assert suffix == FIELD + base64.b64encode(struct.pack(f'<{len(words + offsets)}I', *(words + offsets)))

    tag = data['boot_tag']
    assert inspect(archive, tag, 2)['copies_received'] == 0
    suffix_line = archive.find(b',ds366=')
    end = archive.index(b'\r\n', suffix_line)
    early = archive[:suffix_line] + suffix + archive[end:]
    actual = inspect(early, tag, 2, full=full)
    result = actual['fixed_250ms']
    assert actual['full_scanout_cross_checked'] and actual['copies_received'] == 1
    assert result['confirmed_DSI_swaps'] == 7 and result['swaps_with_changed_RGB_samples'] == 6
    assert actual['unique_complete_panel_frames_per_second'] is None
    assert inspect(early[:suffix_line+len(suffix)], tag, 2)['copies_received'] == 0

    def rejects(call):
        try:
            call()
        except ValueError:
            return
        raise AssertionError('invalid input accepted')

    rejects(lambda: inspect(early, '0'*32, 2))
    rejects(lambda: inspect(early, tag, 1))
    rejects(lambda: inspect(archive[:suffix_line] + suffix*2 + archive[end:], tag, 2))
    changed = copy.deepcopy(full)
    changed['live_scanout']['frames'][0]['completed_us'] += 1
    rejects(lambda: inspect(early, tag, 2, full=changed))
    rejects(lambda: decode(base64.b64encode(struct.pack(f'<{len(words + offsets)}I',
                                                       *(words + offsets[:1]+offsets[:-1]))), 2))
    changed_words = words.copy()
    changed_words[9] |= 1 << words[6]
    rejects(lambda: decode(base64.b64encode(struct.pack(f'<{len(words + offsets)}I',
                                                       *(changed_words + offsets))), 2))
    (args.out/'result.json').write_text(json.dumps(dict(
        passed=True, evidence='Synthetic ds381 overlay made by the native encoder on exact v366 hardware timing',
        source_sha256=hashlib.sha256(fixture.read_bytes()).hexdigest(),
        historical_CDC=pins['serial'], historical_full_analysis=pins['analysis'], fixed_250ms=result,
        command=command, hardware_qualified=False, phone_access=False), indent=2)+'\n')
    print('PASS native CDC budget and fallback, boot binding, and v366 timing cross-check')


if __name__ == '__main__':
    main()
