#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Replay the two built CDC formatters at the boundary of a recorded K80 packet."""

import argparse
import json
from pathlib import Path
import subprocess


def early_formatter(folder):
    owner = (folder / 'source/ZornUfsOwner26.cpp').read_text()
    start = owner.index('    {\n        char staging[96];')
    end = owner.index('    {\n        char delay[22];', start)
    return owner[start:end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--previous-kernel', required=True, type=Path)
    parser.add_argument('--kernel', required=True, type=Path)
    parser.add_argument('--serial', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    deps = (args.kernel / '1230-ZornUfsOwner26.d').read_text().split()
    header, = [part for part in deps if part.endswith('/ZornQueueAdmission397.h')]
    owner = (args.kernel / 'source/ZornUfsOwner26.cpp').read_text()
    start = owner.index('    static bool stagingReported = false;')
    terminal = owner[start:owner.index('    namespace S =', start)]
    session = 'K80 SDIR26' in terminal
    packets = [line for line in args.serial.read_bytes().splitlines()
               if line.startswith(b'K80 GPU PROGRESS ') and b',rgate=' in line]
    if not packets:
        raise ValueError('Expected an archived K80 progress packet with a GPU ready field')
    prefix = max(packets, key=len).split(b',rgate=', 1)[0].split(b',nstg=', 1)[0] + b'\r\n'

    source = f'''#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "{header}"
volatile int native_staged_apps_stage = 2;
volatile int native_staged_apps_files = 5961, native_staged_apps_mib = 1122;
volatile int native_staged_apps_failed = 0, native_staged_apps_error = 0;
{"""int zorn26_session_dir_index = 13, zorn26_session_dir_errno = 0, zorn26_launchd_activation_errno = -1;
constexpr unsigned ZORN_CDC_PENDING270 = ~0u;
static unsigned long long nowUs = 1;
unsigned long long zornTsensTimeUS441() { return nowUs; }""" if session else ""}
constexpr char sample[] = {json.dumps(prefix.decode('ascii'))};
'''
    for name, folder in [('previous', args.previous_kernel), ('current', args.kernel)]:
        source += f'unsigned {name}(char *line, unsigned cap, unsigned size) {{\n'
        source += early_formatter(folder) + '\n    return size;\n}\n'
    source += 'unsigned late(char *line, unsigned cap, unsigned completed) {\n'
    source += terminal + '\n    return 0;\n}\n'
    source += r'''
int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
    const char *field = ",nstg=2/5961/1122/0/0";
    const char *suffix = ",rgate=1";
    char line[4096];
    assert(sizeof(sample) < sizeof(line));
    for (auto formatter : {previous, current}) {
        memcpy(line, sample, sizeof(sample));
        unsigned used = formatter(line, sizeof(line), sizeof(sample) - 1);
        used = ZornQueueAdmission397::append(line, sizeof(line), used, suffix, strlen(suffix));
        std::string expected(sample, sizeof(sample) - 3);
        if (formatter == current || PREVIOUS_STAGING) expected += field;
        expected += suffix;
        expected += "\r\n";
        assert(std::string(line, used) == expected);
    }
    memcpy(line, sample, sizeof(sample));
    assert(current(line, sizeof(sample), sizeof(sample) - 1) == sizeof(sample) - 1);
    assert(memcmp(line, sample, sizeof(sample)) == 0);
    native_staged_apps_stage = 1;
    assert(late(line, sizeof(line), 23) == 0);
    native_staged_apps_stage = atoi(argv[1]);
    if (native_staged_apps_stage < 0) {
        native_staged_apps_failed = 1;
        native_staged_apps_error = 5;
    }
#if SESSION
    if (native_staged_apps_stage > 0) {
        assert(late(line, sizeof(line), 23) == ZORN_CDC_PENDING270);
        if (native_staged_apps_stage == 2) {
            nowUs += 2000000;
        } else {
            zorn26_session_dir_errno = argc == 3 ? 0 : 2;
            zorn26_launchd_activation_errno = zorn26_session_dir_errno;
        }
    }
#endif
    assert(late(line, 4, 24) == 0);
    unsigned length = late(line, sizeof(line), 25);
    char expected[128];
    int bytes = snprintf(expected, sizeof(expected), "K80 NSTG26 25 %d/5961/1122/%d/%d\r\n",
        native_staged_apps_stage, native_staged_apps_failed, native_staged_apps_error);
#if SESSION
    bytes += snprintf(expected + bytes, sizeof(expected) - bytes, "K80 SDIR26 25 %d/%d/%d\r\n",
                      zorn26_session_dir_index, zorn26_session_dir_errno, zorn26_launchd_activation_errno);
#endif
    assert(length == unsigned(bytes) && std::string(line, length) == expected);
    assert(late(line, sizeof(line), 26) == 0);
}
'''
    out = args.out.resolve()
    out.mkdir()
    fixture = out / 'cdc-replay.cpp'
    previous_staging = 'size = ZornQueueAdmission397::append(' in early_formatter(args.previous_kernel)
    fixture.write_text(f'#define SESSION {int(session)}\n#define PREVIOUS_STAGING {int(previous_staging)}\n' + source)
    binary = out / 'cdc-replay'
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    fixture, '-o', binary], check=True)
    for stage in ('-1', '2', '3'):
        subprocess.run([binary, stage], check=True)
    if session:
        subprocess.run([binary, '3', 'success'], check=True)
    print('PASS early framing, short buffers, and one terminal record for each outcome')


if __name__ == '__main__':
    main()
