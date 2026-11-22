#!/usr/bin/env python3
"""Exercise the old and new CDC formatters at the actual capture line lengths."""

import argparse
import base64
import json
from pathlib import Path
import re
import struct
import subprocess


def formatter(source, name):
    text = (source / 'ZornUfsOwner26.cpp').read_text()
    start = text.index('    // The original formatter appends display then touch')
    if name == 'candidate':
        start = text.rindex('    namespace Queue = ZornQueueAdmission397;', 0, start)
    stop = text.index('    if(size){p->emittedPoint', start)
    return f'''unsigned {name}(char *line, unsigned cap, unsigned size) {{
    unsigned displayBytes = fragment.size(), touchBytes = touch.size();
    const char *displaySummary = fragment.data();
    uint32_t display[Display::Words]{{}};
    display[Display::StartUs] = session.startUs;
    display[Display::Completed] = admission.count;
{text[start:stop]}    return size;
}}
'''


def capture_fields(path):
    for row in path.read_bytes().split(b'\r\n'):
        data = re.fullmatch(rb'(.*?)(,ds381=[^,]+)(,ts371=[^,]+)(,qa397=[^,]+),ls400=[^,]+', row)
        if data:
            _, frames = struct.unpack_from('<II', base64.b64decode(data[4].split(b'=', 1)[1], validate=True))
            yield [*(item.decode('ascii') for item in data.groups()), str(frames)]


HARNESS = r'''
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "ZornEarlyDsiTiming381.h"
#include "ZornQueueAdmission397.h"
#include "ZornScaledStageTrace408.h"
#include "ZornSustainedScanout400.h"
namespace Display = ZornEarlyDsiTiming381;
static ZornSustainedScanout400::Summary session{114461809,126462840,114492603,126461670,265,253,12,12,11,0};
static ZornScaledStageTrace408::Summary staging{session.startUs,1,12582912,255,253,
    2782994944,230000,2400,1500000,0};
static ZornQueueAdmission397::Trace admission{session.startUs,15};
static bool publishSession = true;
static std::string fragment, touch, queue;
bool zorn26_sustained_scanout_snapshot400(decltype(session) &out) { out = session; return publishSession; }
bool zorn26_scaled_stage_snapshot408(decltype(staging) &out) { out = staging; return true; }
bool zorn26_queue_admission_snapshot397(decltype(admission) &out) { out = admission; return true; }
bool zorn26_scanout_loss_snapshot431(uint32_t (&out)[7]) {
    out[0] = session.startUs; out[1] = session.attempts; out[2] = 19; out[4] = 0x4f;
    return true;
}
void zorn26_base64_encode(char *out, const uint8_t *, unsigned bytes) {
    const auto value = queue.substr(ZornQueueAdmission397::PrefixBytes);
    assert(value.size() == 4 * ((bytes + 2) / 3));
    memcpy(out, value.data(), value.size());
}
'''


EXERCISE = r'''
std::string emit(unsigned (*write)(char *, unsigned, unsigned), unsigned cap, const std::string &prefix) {
    std::vector<char> out(cap);
    assert(prefix.size() + 2 < cap);
    memcpy(out.data(), (prefix + "\r\n").c_str(), prefix.size() + 3);
    const unsigned count = write(out.data(), cap, prefix.size() + 2);
    assert(count < cap && out[count] == 0 && count == strlen(out.data()));
    assert(std::string(out.data(), prefix.size()) == prefix);
    assert(strcmp(out.data() + count - 2, "\r\n") == 0);
    return std::string(out.data(), count - 2);
}

int main() {
    unsigned rows = 0;
    for (auto &row : fixtures) {
        const std::string prefix = std::string(row[0]) + row[1] + row[2];
        fragment = row[1]; touch = row[2]; queue = row[3];
        admission.count = std::stoul(row[4]);
        auto full = emit(original, 4096, prefix);
        assert(full == emit(candidate, 4096, prefix));
        assert(full.find(",st408=") != std::string::npos);
        auto crowded = emit(original, 3072, prefix);
        assert(crowded.find(",qa397=") != std::string::npos && crowded.find(",st408=") == std::string::npos);
        assert(emit(candidate, 3072, prefix) == prefix + full.substr(full.find(",ls400=")));
        ++rows;
    }
    assert(rows >= 18);
    const auto prefix = std::string("prefix") + fragment + touch;
    session.retain = 1;
    const auto full = emit(candidate, 4096, prefix);
    const auto ls = full.find(",ls400="), st = full.find(",st408="), lo = full.find(",lo431=");
    assert(ls < st && st < lo);
    const auto minimum = prefix + full.substr(ls, st - ls) + full.substr(lo);
    assert(emit(candidate, minimum.size() + 3, prefix) == minimum);
    publishSession = false;
    assert(emit(candidate, 3072, prefix) == emit(original, 3072, prefix));
    std::printf("PASS %u archived line lengths, terminal loss priority and unchanged unconstrained output\n", rows);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline_source', type=Path)
    parser.add_argument('candidate_source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('captures', type=Path, nargs='+')
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    rows = [row for capture in args.captures for row in capture_fields(capture)]
    fixture = '\n'.join('    {' + ','.join(json.dumps(field) for field in row) + '},' for row in rows)
    test = args.output / 'test.cpp'
    test.write_text(HARNESS + formatter(args.baseline_source, 'original') +
                    formatter(args.candidate_source, 'candidate') +
                    'static const char *fixtures[][5] = {\n' + fixture + '\n};\n' + EXERCISE)
    binary = args.output / 'test'
    command = ['xcrun', 'clang++', '-std=c++17', '-O1', '-g', '-Wall', '-Werror',
               '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
               '-I', str(args.candidate_source), str(test), '-o', str(binary)]
    subprocess.run(command, check=True)
    output = subprocess.check_output([binary.resolve()], text=True)
    (args.output / 'result.json').write_text(json.dumps(dict(passed=True, output=output, command=command),
                                                        indent=2) + '\n')
    print(output, end='')


if __name__ == '__main__':
    main()
