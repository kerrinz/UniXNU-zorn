// SPDX-License-Identifier: BSD-2-Clause-Patent
// clang++ -std=c++17 tests/zorn-mpss-host.cpp -o /tmp/zorn-mpss-host
#include "../drivers/ZornAudio/ZornMpssIcc.h"
#include "../drivers/ZornAudio/ZornMpssIpa.h"
#include "../drivers/ZornAudio/ZornMpssDsm.h"
#include <cassert>
#include "../drivers/ZornAudio/ZornMpssReason.h"
#include <initializer_list>
#include <cstring>
using namespace ZornMpss;

int main() {
    char name[40];
    assert(sourceName("fatal: path/rc_init.c:123 private",name) && !strcmp(name,"rc_init.c"));
    assert(sourceName("driver.cpp(1)",name) && !strcmp(name,"driver.cpp"));
    assert(!sourceName("12345_test.c: data",name) && !name[0]);
    assert(!sourceName("device.com key.hmac",name) && !name[0]);
    unsigned sequence = 0;
    auto publish = [&](uint32_t bit) { sequence = sequence * 10 + bit; return true; };
    assert(!answerIpaClock(2,0,true,true,false,publish));
    assert(!answerIpaClock(1,0,false,true,false,publish));
    assert(!answerIpaClock(1,0,true,false,false,publish));
    assert(!answerIpaClock(1,0,true,true,true,publish));
    assert(!answerIpaClock(1,0,true,true,false,[](uint32_t bit) { assert(bit == 2); return false; }));
    assert(answerIpaClock(1,0,true,true,false,publish) && sequence == 21);
    assert(!answerIpaClock(1,3,true,true,false,publish) && sequence == 21);
    assert(answerIpaClock(1,2,true,true,false,publish) && sequence == 211);
    assert(metadataSlot(38,5296).start == 0xd39f0000ULL);
    assert(metadataSlot(15,4204).start == 0xd39f4000ULL);
    assert(metadataSlot(4,9264).start == 0xd39f8000ULL);
    assert(!metadataSlot(15,16385).length && !metadataSlot(38,16385).length);
    assert(!metadataSlot(4,32769).length && !metadataSlot(0,1).length);
    assert(!metadataSlot(15,0).length);
    IpaCaps caps;
    assert(ipaCapabilities(0x10101020,0x0a00,caps) && caps.fitsReference());
    assert(!caps.hasTx(16) && !caps.hasRx(15) && !caps.hasRx(32));
    assert(gsiChannels[3].channel==1 && gsiChannels[3].pipe==24 && modemWanConsumer==22);
    auto shortRx=caps;
    shortRx.rx=8;
    assert(!shortRx.fitsReference());
    GsiPlan gsi = {};
    unsigned reads = 0, enabled = 0, channels = 14, rings = 4;
    auto readGsi = [&](unsigned reg) {
        ++reads;
        if (reg == gsiStatus) return enabled;
        if (reg == gsiHwParam2) return channels;
        assert(reg == gsiHwParam4);
        return rings;
    };
    auto plan = [&](bool authenticated, unsigned end = 0x2000a000) {
        return planGsi(authenticated,caps,0x20000000,end,readGsi,gsi);
    };
    assert(!plan(false) && !reads);
    assert(!plan(true) && reads == 1);
    enabled = 1;
    assert(plan(true) && gsi.next == 0x2000a000 && gsi.rings[2].event == 0x20006000);
    assert(!plan(true,0x20009fff) && !gsi.next);
    channels = 13;
    assert(!plan(true));
    channels = 14;
    rings = 3;
    assert(!plan(true));
    assert(ipaCapabilities(0x10071017,0x000209ff,caps) && !caps.fitsReference() && caps.offset==16);
    assert(!ipaCapabilities(0x10101121,0x0a00,caps) && !caps.tx);
    assert(!ipaCapabilities(0xff101020,0x0a00,caps));
    assert(!ipaCapabilities(0x10101020,UINT32_MAX,caps));
    Descriptor d;
    for (unsigned i = 0; i < count; ++i) {
        assert(encode(d, 0x1000, i) && d.source == 3 && d.target.vmid == 15);
        assert(encode(d, 0x1000, i, true) && d.source == 15 && d.target.vmid == 3);
        assert(d.memory.start == dsm[i].start && d.memory.length == dsm[i].length);
        assert(d.target.permissions == 6 && d.extra[1] == 0x1080);
    }
    assert(!encode(d, 1, 0) && !encode(d, 0x1000, count, true));
    assert(!encodeRmtfs(d, 1, false));
    assert(encodeRmtfs(d, 0x1000, false) && d.source == 3 && d.target.vmid == 3);
    assert(d.secondTarget.vmid == 15 && d.extra[0] == 4 && d.extra[2] == 48);
    assert(encodeRmtfs(d, 0x1000, true) && d.secondSource == 15 && d.source == 3);
    assert(d.target.vmid == 3 && d.extra[0] == 8 && d.extra[2] == 24);
    uint8_t data[512] = {};
    auto put = [&](unsigned off, uint32_t v) { memcpy(data + off, &v, 4); };
    put(4, QCOM_CMD_DB_MAGIC);
    put(8, 5);
    put(12, (7u << 16) | 168);
    const char *names[] = {"MC0","ACV","CE0","SN3","SN0","SH1","SH0"};
    for (unsigned i = 0; i < 7; ++i) {
        unsigned entry = 144 + i * 24;
        memcpy(data + entry, names[i], 3);
        put(entry + 16, 0x50000 + 4*i);
        put(entry + 20, (i * 8 << 16) | 8);
        put(312 + i*8, 1000000);
        put(316 + i*8, 1 | ((3 - i/2) << 16));
    }
    HoujiCmdDb db = {[](void *p, uint32_t at, uint32_t *v) {
        memcpy(v, static_cast<uint8_t *>(p) + at, 4);
        return 1;
    }, data, sizeof(data), 0, 0};
    IccPlan p;
    assert(planIcc(db,Path::Bus,p)==0 && p.count==2 && p.groups==1);
    assert(p.votes[0].word==0x2fffffff && p.votes[1].word==0x60000001);
    assert(planIcc(db,Path::Crypto,p)==0 && p.count==7 && p.groups==4);
    for (unsigned i=0; i<p.count; ++i) {
        if (i) assert(p.votes[i-1].vcd <= p.votes[i].vcd);
        assert(bool(p.votes[i].word & (1u<<30)) ==
               (i+1==p.count || p.votes[i].vcd!=p.votes[i+1].vcd));
    }
    DdrState cpu = {{0x50018, 0x50000, 0x50004},
                    {0x60004001, 0x20008002, 0x60000004}, Bandwidth::Off};
    bool uncertain = false;
    unsigned calls = 0;
    uint32_t last[8] = {};
    auto submit = [&](const uint32_t *addr, const uint32_t *word, unsigned n) {
        assert(n && n <= 4);
        for (unsigned j = 0; j < n; ++j) {
            assert(bool(word[j] & (1u << 30)) == (j+1 == n));
            last[(addr[j]-0x50000)/4] = word[j];
        }
        ++calls;
        return 0;
    };
    assert(!transition(p,cpu,Bandwidth::Crypto,uncertain,submit));
    assert(calls == p.groups && last[Mc0] == 0x2fffffff && last[Acv] == 0x60000005);
    assert(last[Sh0] == 0x6fffffff);
    assert(!transition(p,cpu,Bandwidth::Crypto,uncertain,submit) && calls == p.groups);
    cpu.word[0] = 0x6000c003;
    assert(!transition(p,cpu,Bandwidth::Bus,uncertain,submit));
    assert(last[Sh0] == cpu.word[0] && last[Mc0] == 0x2fffffff);
    assert(last[Sn0] == 0x20004001 && last[Ce0] == 0);
    cpu.word[1] = 0x20010004;
    assert(!transition(p,cpu,Bandwidth::Off,uncertain,submit));
    assert(last[Mc0] == cpu.word[1] && last[Acv] == cpu.word[2]);
    assert(combined({1,0x60008001,0,Mc0},Bandwidth::Bus,0x20004004) == 0x6000c004);

    auto busy = [](auto,auto,unsigned) { return -16; };
    assert(transition(p,cpu,Bandwidth::Crypto,uncertain,busy) == -16 && !uncertain);
    unsigned attempts = 0;
    auto partial = [&](auto,auto,unsigned) { return ++attempts == 2 ? -16 : 0; };
    assert(transition(p,cpu,Bandwidth::Crypto,uncertain,partial) == -16 && uncertain);
    assert(transition(p,cpu,Bandwidth::Crypto,uncertain,partial) == -16 && attempts == 2);
    uncertain = false;
    auto timeout = [](auto,auto,unsigned) { return -60; };
    assert(transition(p,cpu,Bandwidth::Crypto,uncertain,timeout) == -60 && uncertain);
    uncertain = false;
    cpu.address[0] = 0;
    assert(transition(p,cpu,Bandwidth::Crypto,uncertain,partial) == -16 && attempts == 2);
    for (unsigned i=0; i<7; ++i) put(316+i*8, 1);
    assert(planIcc(db,Path::Crypto,p)==QcomRpmhArgument && !p.count);
    put(312,0);
    assert(planIcc(db,Path::Bus,p)==QcomRpmhCorrupt && !p.count);
    // Both CE0 and CN0 are live in the merged plan, plus the separate IP0.
    put(12,(9u << 16) | 216);
    memset(data+312,0,48);
    memcpy(data+312,"CN0",3);
    memcpy(data+336,"IP0",3);
    for (unsigned i=0; i<9; ++i) {
        put(144+i*24+16,i == 8 ? 0x50038 : 0x50000 + 4*i);
        put(144+i*24+20,(i*8 << 16) | 8);
        put(360+i*8,i == 8 ? 40 : 1000000);
        put(364+i*8,1 | ((i/2) << 16));
    }
    IpaPower ipa;
    assert(!planIpaPower(db,ipa) && ipa.address == 0x50038);
    assert(ipa.enable == 0x60000bb8 && ipa.disable == 0x40000000);
    const auto &fabric = ipa.fabric;
    assert(fabric.count == 8 && fabric.groups == 4 && fabric.votes[7].id == Cn0);
    cpu.address[0] = 0x50018;
    assert(matches(fabric,cpu));
    bool held = false;
    unsigned clocks = 0;
    auto clock = [&](const uint32_t *addr,const uint32_t *word,unsigned n) {
        assert(n == 1 && *addr == 0x50038 && *word == (held ? 0x40000000 : 0x60000bb8));
        ++clocks;
        return 0;
    };
    assert(clockTransition(ipa,cpu.mode,true,held,uncertain,clock) == -16 && !clocks);
    assert(!transition(fabric,cpu,Bandwidth::Crypto,uncertain,submit));
    assert(last[Mc0] == 0x2fffffff && last[Cn0] == 0x60000001);
    assert(!clockTransition(ipa,cpu.mode,true,held,uncertain,clock) && held);
    assert(!transition(fabric,cpu,Bandwidth::Bus,uncertain,submit));
    assert(last[Mc0] == 0x2fffffff && !last[Ce0] && last[Sh1] == 0x60000001);
    cpu.word[1] = 0x20008004;
    assert(!transition(fabric,cpu,Bandwidth::Ipa,uncertain,submit));
    assert(last[Mc0] == (0x20000000 | 39u << 14 | 475u));
    assert(last[Acv] == 0x60000005 && last[Sn0] == (0x20000000 | 37u << 14 | 118u));
    cpu.word[1] = 0x20010300;
    assert(combined(fabric.votes[0],cpu.mode,cpu.word[1]) == (0x20000000 | 41u << 14 | 768u));
    assert(!transition(fabric,cpu,Bandwidth::Crypto,uncertain,submit));
    assert(clockTransition(ipa,cpu.mode,false,held,uncertain,busy) == -16 && held && !uncertain);
    assert(!clockTransition(ipa,cpu.mode,false,held,uncertain,clock) && !held && clocks == 2);
    assert(!transition(fabric,cpu,Bandwidth::Off,uncertain,submit));
    assert(last[Mc0] == cpu.word[1] && last[Acv] == cpu.word[2] && last[Cn0] == 0x60000001);
    assert(last[Sn0] == 0x20004001 && last[Sn3] == 0x40000000);
    assert(clockTransition(ipa,Bandwidth::Crypto,true,held,uncertain,timeout) == -60 && uncertain);
    assert(transition(fabric,cpu,Bandwidth::Crypto,uncertain,submit) == -16);
    for (auto unit : {0u,1u,41u}) {
        put(424,unit);
        assert(planIpaPower(db,ipa) == QcomRpmhNoLevel && !ipa.address);
    }
    put(8,3);
    assert(planIcc(db,Path::Bus,p)==QcomRpmhMissing && !p.count);
}
