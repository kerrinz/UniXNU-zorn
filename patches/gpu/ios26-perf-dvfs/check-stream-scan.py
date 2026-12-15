#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Compile both real conflict loops against the same fake register bank."""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser()
parser.add_argument('--source', required=True, type=Path, help='bench kernel/source directory')
args = parser.parse_args()
here = Path(__file__).resolve().parent
name = 'ZornGen7SmmuStream26.cpp'
original = (here.parents[2] / 'native/ios26' / name).read_text()
trial = (args.source / name).read_text()
skip = '++omitted;continue;' in trial


def loop(source, method):
    start = source.index('IOReturn ZornGen7SmmuStream26::verifyActiveConflicts()')
    end = source.index('IOReturn ZornGen7SmmuStream26::faultActiveForRuntime()', start)
    return source[start:end].replace('ZornGen7SmmuStream26::verifyActiveConflicts', method)


code = r"""
#include "ZornStreamTrace26.h"
#include <cassert>
#include <vector>
#include <algorithm>
using IOReturn = int;
enum { kIOReturnIOError = 1, kIOReturnExclusiveAccess = 2 };
uint32_t zorn_bench_epoch;
unsigned current_thread() { return 1; }
unsigned thread_tid(unsigned i) { return i; }
uint64_t zorn_direct_vm_now_us() { static uint64_t n; return ++n; }
struct Stamp { ZornStreamTrace26 stream; } sample;
struct Paths { Stamp *find(unsigned) { return &sample; } };
struct Bench { Paths paths; } zornBenchScan26;
""" + original[original.index('bool overlap('):original.index('\n}', original.index('bool overlap('))] + r"""
struct Storage {
    struct Slot { uint32_t smr, s2cr; } regs[3]{};
    unsigned slot = 1, groups = 3, bank = 7, effective = 0x12;
    bool matching, extended, stopped = false;
    unsigned fault, verifyFail, checks = 0;
    std::vector<unsigned> reads;
    int read(unsigned addr, uint32_t &out) {
        reads.push_back(addr);
        if (addr == fault) return 1;
        unsigned idx = (addr & 0x3ff) / 4;
        assert(idx < groups && idx != slot);
        out = addr < 0xc00 ? regs[idx].smr : regs[idx].s2cr;
        return 0;
    }
""" + original[original.index('    bool valid('):original.index('\n};', original.index('    bool valid('))] + r"""
};
Storage *storage_;
int verifyActive() { return ++storage_->checks == storage_->verifyFail ? 3 : 0; }
""" + loop(original, 'baseline') + loop(trial, 'candidate') + r"""
int main() {
    for (unsigned mode : {0u,1u,2u})
    for (unsigned epoch : {0u,1u,2u,3u})
    for (unsigned smr : {0x12u,0x13u,0x80000012u,0x80010013u,0x80000015u})
    for (unsigned s2cr : {7u,8u,0x407u,0x408u,0x10407u})
    for (unsigned fault : {0u,0x800u,0xc00u,0x808u,0xc08u})
    for (unsigned failure : {0u,1u,2u}) {
        Storage a{};
        a.matching = mode != 0; a.extended = mode == 2;
        a.fault = fault; a.verifyFail = failure;
        a.regs[0] = {smr,s2cr}; a.regs[2] = {0x80000020,0x408};
        Storage b = a;
        zorn_bench_epoch = epoch;
        sample = {};
        storage_ = &a; int before = baseline();
        storage_ = &b; int after = candidate();
        bool omit = SKIP && (epoch & 1) && mode == 1 && !a.valid(a.regs[0]);
        if (omit && fault == 0xc00 && failure != 1) {
            assert(before == kIOReturnIOError && a.stopped);
            assert(after == (failure == 2 ? 3 : 0) && !b.stopped && b.checks == 2);
            assert((b.reads == std::vector<unsigned>{0x800,0x808,0xc08}));
        } else {
            assert(before == after && a.checks == b.checks && a.stopped == b.stopped);
            if (omit) a.reads.erase(std::remove(a.reads.begin(),a.reads.end(),0xc00), a.reads.end());
            assert(a.reads == b.reads);
        }
        bool recorded = (epoch & 1) && !after;
        assert(sample.stream.count == unsigned(recorded));
        if (recorded) {
            assert(sample.stream.slots == 2 && sample.stream.skipped == unsigned(omit));
            assert(sample.stream.legacy == unsigned(mode == 1));
        }
    }
}
"""
with tempfile.TemporaryDirectory() as temp:
    source = Path(temp) / 'check.cpp'
    source.write_text(code.replace('SKIP', 'true' if skip else 'false'))
    binary = source.with_suffix('')
    subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(args.source), str(source), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print('PASS 4500 conflict loop comparisons, legacy invalid S2CR omission =', skip)
