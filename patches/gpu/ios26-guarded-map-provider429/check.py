#!/usr/bin/env python3
"""Compile and test the linked provider-claim admission code with a host parser."""

import argparse
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()

    owner = args.source.read_text()
    start = owner.index('    unsigned claimSelection=0;')
    end = owner.index('    IOLockLock(p->gate_);', start)
    checks = r'''
#include <cassert>
#include <cstring>
#include <optional>

using IOReturn = int;
constexpr IOReturn kIOReturnSuccess = 0;
constexpr IOReturn kIOReturnNotReady = -1;
static std::optional<unsigned> explicitClaimArg, guardedMapsArg;

static bool PE_parse_boot_argn(const char *name, unsigned *value, unsigned size)
{
    assert(size == sizeof(*value));
    const bool claim = !std::strcmp(name, "zorn26_gpu_provider_claim");
    assert(claim || !std::strcmp(name, "zorn26_gpu_guarded_maps"));
    const auto argument = claim ? explicitClaimArg : guardedMapsArg;
    if (!argument) return false;
    *value = *argument;
    return true;
}

struct Parent {
    bool fail;
    unsigned count = 0;
    int prepareGpuProviderClaims() { ++count; return fail ? kIOReturnNotReady : kIOReturnSuccess; }
    bool gpuProviderClaimsHeld() const { return count == 1 && !fail; }
};

static void test(std::optional<unsigned> claim, std::optional<unsigned> maps,
                 bool ready, bool shareParent, bool open, bool inactive, bool fail,
                 bool expectedRequest, bool expectedAttempt, bool expectedHeld)
{
    explicitClaimArg = claim;
    guardedMapsArg = maps;
    Parent parent{fail};
    const struct { Parent *parent; } s{&parent};
    const struct { bool isOpen; bool isInactive; } gpuProvider{open, false}, gmuProvider{false, inactive};
''' + owner[start:end] + r'''
    assert(claimRequested == expectedRequest && claimAttempted == expectedAttempt && claimHeld == expectedHeld);
    assert(claimRaw == (expectedHeld ? kIOReturnSuccess : kIOReturnNotReady));
    assert(parent.count == unsigned(expectedAttempt));
}

int main()
{
    test({},  {}, true, true,  false, false, false, false, false, false);
    test({},   0, true, true,  false, false, false, false, false, false);
    test({},   2, true, true,  false, false, false, false, false, false);
    test({},   1, true, true,  false, false, false, true,  true,  true);
    test(1,   {}, true, true,  false, false, false, true,  true,  true);
    test(1,    0, true, true,  false, false, false, true,  true,  true);
    test(0,    1, true, true,  false, false, false, false, false, false);
    test(2,    1, true, true,  false, false, false, false, false, false);
    test({},   1, false, true,  false, false, false, true,  false, false);
    test({},   1, true, false, false, false, false, true,  false, false);
    test({},   1, true, true,  true,  false, false, true,  false, false);
    test({},   1, true, true,  false, true,  false, true,  false, false);
    test({},   1, true, true,  false, false, true,  true,  true,  false);
}
'''
    args.output.mkdir(parents=True, exist_ok=False)
    source = args.output/'test.cpp'
    binary = args.output/'test'
    source.write_text(checks)
    subprocess.run(['xcrun', 'clang++', '-std=c++17', '-Werror', '-Wall', str(source), '-o', str(binary)],
                   check=True)
    subprocess.run([binary.resolve()], check=True)
    print('PASS 13 provider request, input guard, explicit override and claim failure cases')


if __name__ == '__main__':
    main()
