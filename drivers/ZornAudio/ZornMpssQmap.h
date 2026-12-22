// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace ZornMpss {
// K80 include/linux/if_rmnet.h and rmnet_map_data.c. Fixed MAPv5
// checksum extension. Never infer a valid IP checksum from transport
// headers. The IP stack supplies complete checksums on transmission.
struct Qmap {
    static constexpr unsigned header = 8;
    static unsigned be16(const uint8_t *v) { return (unsigned(v[0])<<8)|v[1]; }
    static bool validIp(const uint8_t *ip,unsigned n) {
        if (!ip || n < 20) return false;
        if (ip[0]>>4 == 4) {
            const unsigned ihl = (ip[0]&15)*4;
            return ihl >= 20 && ihl <= n && be16(ip+2) == n;
        }
        return ip[0]>>4 == 6 && n >= 40 && be16(ip+4) == n-40;
    }
    static unsigned encode(uint8_t *out,unsigned room,uint8_t mux,
                           const uint8_t *ip,unsigned n) {
        if (!out || !mux || mux == 255 || n > 65535 || n+header > room ||
            !validIp(ip,n)) return 0;
        out[0] = 0x40;
        out[1] = mux;
        out[2] = uint8_t(n>>8);
        out[3] = uint8_t(n);
        out[4] = 2u<<1;
        out[5] = out[6] = out[7] = 0;
        __builtin_memcpy(out+header,ip,n);
        return n+header;
    }
    template<class Receive>
    static bool parse(const uint8_t *data,unsigned bytes,uint8_t first,uint8_t last,Receive receive) {
        if (!data || !bytes || !first || last == 255 || first > last) return false;
        while (bytes) {
            if (bytes < 4) return false;
            const bool control = data[0]&0x80;
            const bool extended = data[0]&0x40;
            const unsigned pad = data[0]&63, size = be16(data+2);
            const unsigned prefix = extended ? header : 4;
            if (bytes < prefix+size || size <= pad) return false;
            if (extended && data[4] != (2u<<1)) return false;
            if (!control && data[1] >= first && data[1] <= last) {
                if (!extended || !validIp(data+prefix,size-pad)) return false;
                receive(data[1],data+prefix,size-pad);
            }
            bytes -= prefix+size;
            data += prefix+size;
        }
        return true;
    }
    template<class Receive>
    static bool ingress(const uint8_t *data,unsigned bytes,uint8_t mux,Receive receive) {
        return parse(data,bytes,mux,mux,[&](uint8_t,const uint8_t *ip,unsigned length) {
            receive(ip,length);
        });
    }
    template<class Receive>
    static bool ingressAny(const uint8_t *data,unsigned bytes,Receive receive) {
        return parse(data,bytes,1,4,[&](uint8_t mux,const uint8_t *ip,unsigned length) {
            receive(mux,ip,length,ip[0]>>4);
        });
    }
};
}
