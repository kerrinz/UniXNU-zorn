// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornMigrationDataOverlay26.h"
#include <cassert>
#include <cstdlib>
#include <vector>

using namespace ZornMigrationData;
struct Ops {
    std::vector<uint8_t> bytes;
    size_t budget;
    uint8_t *allocate() { if (!budget) return nullptr; --budget; return new uint8_t[pageSize]; }
    size_t read(size_t off, void *p, size_t n) { memcpy(p, bytes.data()+off, n); return n; }
    size_t copy(size_t off, const void *p, size_t n) { memcpy(bytes.data()+off, p, n); return n; }
};

int main()
{
    uint8_t *pages[3] = {}, scratch[pageSize];
    RamSparseDisk disk{pages, 3*pageSize, 0};
    auto base = [](uint64_t i, uint8_t *p) { memset(p, int(i+1), pageSize); return true; };
    Ops ops{std::vector<uint8_t>(3*pageSize, 0), 2};
    std::vector<uint8_t> record(recordSize);
    record[0] = 1;
    memset(record.data()+36, 8, pageSize);
    auto verify = [](const uint8_t *p, const uint8_t *expected) { return p[0] == expected[0]; };
    auto alloc = [&]() { return ops.allocate(); };
    assert(!ZornMigrationData::import(disk,record.data(),record.size(),scratch,base,alloc,verify));
    record[4] = 2;
    assert(ZornMigrationData::import(disk,record.data(),record.size(),scratch,base,alloc,verify));
    Error error;
    assert(transfer(disk,false,0,disk.bytes,scratch,base,ops,error) == disk.bytes);
    assert(ops.bytes[0]==1 && ops.bytes[pageSize]==8 && ops.bytes[2*pageSize]==3);
    memset(ops.bytes.data(),9,4);
    assert(transfer(disk,true,pageSize-2,4,scratch,base,ops,error)==4);
    assert(transfer(disk,true,2*pageSize-1,3,scratch,base,ops,error)==1 && error==Error::NoMemory);
    assert(transfer(disk,false,pageSize-3,6,scratch,base,ops,error)==6);
    assert(ops.bytes[0]==1 && ops.bytes[1]==9 && ops.bytes[4]==9 && ops.bytes[5]==8);
    assert(!transfer(disk,true,disk.bytes,1,scratch,base,ops,error) && error==Error::Invalid);
    auto fail=[](uint64_t, uint8_t *) { return false; };
    assert(!transfer(disk,false,2*pageSize,1,scratch,fail,ops,error) && error==Error::BaseRead);
    for (auto *p: pages) delete[] p;
}
