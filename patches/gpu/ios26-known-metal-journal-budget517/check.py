#!/usr/bin/env python3
"""Exercise the linked CDC journal scheduler with v516's captured frame sizes."""
import argparse
import json
from pathlib import Path
import re
import subprocess


def replay(source, archive, work):
    proof = json.loads(archive.read_text())
    wire = Path(proof['cdc_raw']['path']).read_bytes()
    packets = []
    for row in re.findall(rb'K80 GPU PROGRESS ' + proof['boot_tag'].encode() + rb' [^\r\n]*', wire):
        match = re.search(rb',jl=(1/[^,]+),jb=[A-Za-z0-9+/=]*', row)
        if not match:
            continue
        fields = match[1].split(b'/')
        published, actual = int(fields[5], 16), int(fields[-1], 16)
        tail = row[match.end():]
        reports = re.search(rb',(?:ls400|st408|lo431|rgb453|tm462|pg470|pc502|lg483)=', tail)
        reserved = len(tail) - reports.start() if reports else 0
        base = len(row) - len(match[0]) - reserved + 2
        packets.append((base, published, reserved, actual))
    assert sum(row[-1] for row in packets) == 3735 and packets[-1][1] == 6334
    frames = ',\n'.join('{' + ', '.join(map(str, row)) + '}' for row in packets)
    owner = (source / 'ZornUfsOwner26.cpp').read_text()
    encode = owner[owner.index('static void zorn26_base64_encode('):
                   owner.index('\n#include "ZornJournalWire248.h"')]
    begin = owner.index('    uint8_t journalByte = 0;')
    reserve = owner[begin:owner.index('    const auto appendDisplay', begin)]
    cap = reserve[reserve.index('    const unsigned reports'):]

    work.mkdir(parents=True, exist_ok=False)
    fixture = work / 'actual-budget.cpp'
    fixture.write_text('''#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include "ZornJournalWire248.h"
''' + encode + '''
static uint32_t published;
static bool unavailable, gap;
int zorn26_journal_snapshot248(uint32_t cursor, void *out, uint32_t cap, ZornJournalSnapshot248 *s)
{
    if (unavailable || cursor > published) return 0;
    *s = {};
    s->unique = 10; s->pid = 10; s->published = s->reserved = published;
    s->gaps = gap; s->offset = cursor; s->bytes = std::min(published - cursor, cap);
    for (uint32_t i = 0; i < s->bytes; ++i) static_cast<uint8_t *>(out)[i] = (cursor + i) % 251;
    return 1;
}
static unsigned next(bool updated, unsigned size, unsigned reserved, uint32_t &journalCursor248)
{
    char line[3072]{};
    constexpr auto cap = sizeof(line);
    memset(line, '.', size - 2);
    memcpy(line + size - 2, "\\r\\n", 3);
    unsigned sustainedBytes = reserved, gapBytes = reserved ? 1 : 0;
    if (gapBytes) --sustainedBytes;
    unsigned stageBytes = 0, lossBytes = 0, rgbBytes = 0, timingBytes = 0;
    unsigned cadenceBytes = 0, longGapBytes = 0, linkBytes = 0, busyBytes = 0;
    const auto selected = [&]() {
        if (updated) {
''' + reserve + '''
            return journalCap;
        }
''' + cap + '''
        return journalCap;
    }();
    const auto len = zorn_journal_append248(line, selected, size, journalCursor248,
        zorn26_journal_snapshot248, zorn26_base64_encode);
    assert(len && len < cap && line[len - 2] == '\\r' && line[len - 1] == '\\n');
    return selected;
}
int main()
{
    const unsigned frames[][4] = {
''' + frames + '''
    };
    uint32_t oldCursor = 0, newCursor = 0;
    unsigned reportsAfterDrain = 0;
    for (const auto &frame : frames) {
        published = frame[1];
        const uint32_t before = oldCursor;
        next(false, frame[0], frame[2], oldCursor);
        assert(oldCursor - before == frame[3]);
        const auto run = next(true, frame[0], frame[2], newCursor);
        if (newCursor == published && run < 3072) ++reportsAfterDrain;
    }
    assert(oldCursor == 3735 && newCursor == 6334 && reportsAfterDrain >= 1);
    uint32_t cursor = 0;
    unavailable = true;
    assert(next(true, 2100, 500, cursor) == 2572 && cursor == 0);
    unavailable = false;
    gap = true;
    assert(next(true, 2100, 500, cursor) == 2572 && cursor != 0);
    printf("PASS journal old=%u new=%u report packets after drain=%u\\n", oldCursor, newCursor, reportsAfterDrain);
}
''')
    binary = work / 'check'
    subprocess.run(['/usr/bin/clang++', '-std=c++17', '-fsanitize=address,undefined',
                    '-I', str(source), str(fixture), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source', 'archive', 'work'):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    replay(args.source.resolve(), args.archive.resolve(), args.work.resolve())
