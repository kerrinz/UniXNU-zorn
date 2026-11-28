// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../../../native/display/ZornFt3683AppsSmmuLease.h"
#include <cassert>
#include <memory>

namespace Dma = ZornFt3683DmaMemory;
namespace Smmu = ZornFt3683AppsSmmu;

struct Port {
    static constexpr unsigned UfsBank = 70;
    static constexpr unsigned FirmwareSlot = 3;
    uint32_t regs[Smmu::ApertureBytes / 4]{};
    unsigned writes = 0;
    size_t failAt = SIZE_MAX;
    uint32_t &reg(size_t offset)
    {
        assert(offset % 4 == 0 && offset < Smmu::ApertureBytes);
        return regs[offset / 4];
    }
    static size_t bank(unsigned index) { return 0x80000 + index * 0x1000; }
    Port()
    {
        reg(0) = 0x2d0406;
        reg(0x20) = 0x4c017e6b;
        reg(0x24) = 0x60000047;
        reg(0x28) = 0x1222;
        reg(0x800 + 4 * FirmwareSlot) = 0x80021c00;
        reg(0xc00 + 4 * FirmwareSlot) = 3;
        reg(0x800 + 4 * 104) = 0x80000060;
        reg(0xc00 + 4 * 104) = UfsBank;
        reg(0x800) = 0x33; // Invalid, but left populated by firmware.
        reg(0xc04) = Smmu::Fault;
        reg(bank(69) + 4) = 1; // Unexplained ACTLR; preserve this bank.
        reg(bank(5)) = 1;
        reg(0x1800 + 5 * 4) = 1;
        reg(bank(5) + 0x24) = 68u << 16; // Firmware assigned ASID 68 outside its bank.
        reg(0x1000 + 67 * 4) = 0x10000;
    }
    ArmSmmu4KIo io()
    {
        return {this, Smmu::ApertureBytes,
            [](void *ctx, size_t at, uint32_t *v) {
                *v = static_cast<Port *>(ctx)->reg(at); return 0;
            },
            [](void *ctx, size_t at, uint64_t *v) {
                auto &p = *static_cast<Port *>(ctx);
                assert(at % 8 == 0);
                *v = uint64_t(p.reg(at)) | (uint64_t(p.reg(at + 4)) << 32);
                return 0;
            },
            [](void *ctx, size_t at, uint32_t v) {
                auto &p = *static_cast<Port *>(ctx);
                p.checkWrite(at);
                p.reg(at) = (at == bank(66) + 0x58 || at == bank(67) + 0x58) ? 0 : v;
                return at == p.failAt ? -1 : 0;
            },
            [](void *ctx, size_t at, uint64_t v) {
                auto &p = *static_cast<Port *>(ctx);
                assert(at % 8 == 0);
                p.checkWrite(at);
                p.reg(at) = uint32_t(v);
                p.reg(at + 4) = uint32_t(v >> 32);
                return at == p.failAt ? -1 : 0;
            },
            [](void *) { return 0; }
        };
    }
    void checkWrite(size_t at)
    {
        assert(at == 0x804 || at == 0x808 || at == 0xc04 || at == 0xc08 ||
               at == 0x1000 + 66 * 4 || at == 0x1000 + 67 * 4 ||
               at == 0x1800 + 66 * 4 || at == 0x1800 + 67 * 4 ||
               (at >= bank(66) && at < bank(68)));
        ++writes;
    }
};

struct Memory {
    alignas(Dma::CpuPageBytes) uint8_t data[Dma::CpuPageBytes]{};
    alignas(Dma::CpuPageBytes) uint64_t tables[2][Dma::CpuPageBytes / 8]{};
    Dma::Page pages[2] = {{reinterpret_cast<uint8_t *>(tables[0]), 0x500018000},
                          {reinterpret_cast<uint8_t *>(tables[1]), 0x50002c000}};
    Dma::Mapping map{};
    Memory()
    {
        assert(Dma::build({data, 0x500004000}, pages[0], pages[1], 36, map) == ArmSmmu4KSuccess);
    }
};

static void exactPair()
{
    auto port = std::make_unique<Port>();
    auto io = port->io();
    Smmu::Lease lease;
    Memory memory;
    assert(lease.prepare(io, Port::UfsBank) == ArmSmmu4KSuccess && !port->writes);
    const auto &plan = lease.plan();
    assert(plan.domains[0].route.sid == 0xb6 && plan.domains[0].route.slot == 1);
    assert(plan.domains[1].route.sid == 0xa3 && plan.domains[1].route.slot == 2);
    assert(plan.domains[0].bank == 67 && plan.domains[1].bank == 66);
    assert(Smmu::ContextFaultSpis[67] == 397 && Smmu::ContextFaultSpis[66] == 396);
    assert(lease.attachQuiesced(io, memory.map, memory.pages, 8) == ArmSmmu4KSuccess);
    assert(lease.phase() == Smmu::Phase::Active);
    assert(port->reg(0x804) == 0x800000b6 && port->reg(0xc04) == 67);
    assert(port->reg(0x808) == 0x800000a3 && port->reg(0xc08) == 66);
    assert((port->reg(Port::bank(67)) & 1u) && (port->reg(Port::bank(66)) & 1u));
    assert(port->reg(Port::bank(67) + 0x20) == uint32_t(memory.pages[0].physical));
    assert(port->reg(Port::bank(66) + 0x20) == uint32_t(memory.pages[1].physical));
    assert(lease.detachStopped(io, 8) == ArmSmmu4KSuccess && lease.phase() == Smmu::Phase::Released);
    assert(port->reg(0x804) == 0 && port->reg(0xc04) == Smmu::Fault);
    assert(port->reg(0x808) == 0 && port->reg(0xc08) == 0);
    assert(!port->reg(Port::bank(67)) && !port->reg(Port::bank(66)));
    assert(!port->reg(Port::bank(67) + 0x20) && !port->reg(Port::bank(66) + 0x20));
    assert(port->reg(0x1000 + 67 * 4) == 0x10000 && !port->reg(0x1000 + 66 * 4));
}

static void refusals()
{
    auto port = std::make_unique<Port>();
    auto io = port->io();
    Smmu::Plan plan{};
    io.register_bytes = 0xd0000;
    assert(Smmu::select(io, Port::UfsBank, plan) == ArmSmmu4KArgument);
    io.register_bytes = Smmu::ApertureBytes;
    port->reg(0x810) = 0x800100b7;
    assert(Smmu::select(io, Port::UfsBank, plan) == ArmSmmu4KOverlap && !port->writes);
    port->reg(0x810) = 0;

    Memory memory;
    Smmu::Lease lease;
    assert(lease.prepare(io, Port::UfsBank) == ArmSmmu4KSuccess);
    port->reg(0xc04) = 0;
    assert(lease.attachQuiesced(io, memory.map, memory.pages, 8) == ArmSmmu4KStateMismatch && !port->writes);
    port->reg(0xc04) = Smmu::Fault;
    const auto root = memory.tables[0][0];
    memory.tables[0][0] = 0;
    assert(lease.attachQuiesced(io, memory.map, memory.pages, 8) != ArmSmmu4KSuccess && !port->writes);
    memory.tables[0][0] = root;
    port->failAt = 0xc08;
    assert(lease.attachQuiesced(io, memory.map, memory.pages, 8) == ArmSmmu4KIoError);
    assert(lease.phase() == Smmu::Phase::Retained && port->writes == 2);
    assert(lease.detachStopped(io, 8) == ArmSmmu4KBusy && port->writes == 2);
    assert(lease.attachQuiesced(io, memory.map, memory.pages, 8) == ArmSmmu4KBusy && port->writes == 2);
}

int main()
{
    exactPair();
    refusals();
}
