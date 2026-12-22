// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "coachz_ipa_cmd_proto.h"
#include "ZornMpssIpa.h"

namespace ZornMpss {
// SM8650 IPA 5.5. Use the common immediate command codec but supply
// v5.5 addresses and sizes. Each chain ends with a distinct completion.
struct IpaCommands {
    static constexpr unsigned bytes = 8192;
    static constexpr uint32_t base = gsiRingBase+gsiRingBytes;
    static constexpr unsigned headerCount = 4, tableCount = 8;
    static constexpr unsigned payloadOffset = 0x200;
    static constexpr unsigned zeroOffset = 4096;
    static constexpr unsigned count = headerCount+tableCount;
    static_assert(payloadOffset+count*32 <= zeroOffset && 0xd48 <= bytes-zeroOffset,
                  "IPA command buffer layout");
    static cic_cmd table(unsigned op,unsigned offset,unsigned hash,unsigned size,unsigned source) {
        auto cmd = cic_table_init(op,0,offset,size,source);
        cic_le64(cmd.payload,source);
        const auto flags = cic_rd64(cmd.payload+8);
        cic_le64(cmd.payload+8,flags | size | (uint64_t(hash)<<12));
        return cmd;
    }
    static bool build(uint8_t *data,unsigned length,uint8_t *tre,unsigned space) {
        if (!data || !tre || length < bytes || space < count*16) return false;
        for (unsigned i = 0; i < bytes; ++i) data[i] = 0;
        // Zero rule, filter bitmap (v5 no global bit), 19 empty rules.
        cic_le64(data+8,(1u<<2)|(1u<<12)|(1u<<15));
        for (unsigned i = 0; i < 19; ++i) cic_le64(data+16+8*i,base);
        unsigned n = 0;
        auto emit = [&](const cic_cmd &cmd) {
            const auto off = payloadOffset+n*32;
            for (unsigned i = 0; i < cmd.len; ++i) data[off+i] = cmd.payload[i];
            const bool last = n+1 == headerCount || n+1 == count;
            cic_tre(tre+n*16,base+off,cmd.len,cmd.opcode,last,true);
            ++n;
        };
        auto clear = [&](unsigned offset,unsigned size) {
            emit(cic_dma_shared_mem(0,offset,size,base+zeroOffset,true));
        };
        emit(cic_hdr_init_local(0,0x1708,0x420,base+zeroOffset));
        clear(0x1b40,0xb20);
        clear(0x2660,0x200);
        clear(0x3898,0xd48);
        emit(table(CIC_CMD_IP_V4_ROUTING_INIT,0x1528,0x1488,0x98,base+16));
        emit(table(CIC_CMD_IP_V6_ROUTING_INIT,0x1668,0x15c8,0x98,base+16));
        auto filter = [&](unsigned op,unsigned at,unsigned hash) {
            emit(table(op,at,hash,32,base+8));
            clear(at+32,0x78-32);
            clear(hash+32,0x78-32);
        };
        filter(CIC_CMD_IP_V4_FILTER_INIT,0x1308,0x1288);
        filter(CIC_CMD_IP_V6_FILTER_INIT,0x1408,0x1388);
        return n == count;
    }
};
}
