// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "coachz_ipa_qmi.h"
#include "ZornMpssIpa.h"

namespace ZornMpss {
// Cold boot only. Reuse QcomBaseband's wire codec, with SM8650 local
// SRAM offsets from ipa_data-v5.5.c and the ipa_qmi_msg.c field types.
// This describes IPA-local resources, never host physical addresses.
inline size_t ipaInitDriver(uint8_t *out,size_t room,uint16_t txn,const IpaCaps &caps) {
    if (!out || !txn || !caps.fitsReference() || caps.offset || caps.bytes != 0x5000 ||
        caps.tx != 16 || caps.rxBase != 16 || caps.rx != 20) return 0;
    ci_buf b = {out,room,0,0};
    ci_header(&b,CI_QMI_REQUEST,txn,CI_INIT_DRIVER);
    ci_tlv_u32(&b,0x10,CI_PLATFORM_MSM_ANDROID);
    ci_tlv_pair(&b,0x11,0x1708,0x1947); // modem header, inclusive
    constexpr unsigned lastRoute = 11-1;
    ci_tlv_pair(&b,0x12,0x1528,lastRoute);
    ci_tlv_pair(&b,0x13,0x1668,lastRoute);
    ci_tlv_u32(&b,0x14,0x1308);
    ci_tlv_u32(&b,0x15,0x1408);
    ci_tlv_pair(&b,0x16,0x3898,0xd48); // modem memory, byte count
    ci_tlv_u32(&b,0x17,gsiChannels[3].pipe);
    ci_tlv_u8(&b,0x18,0); // MPSS loads the microcontroller
    ci_tlv_pair(&b,0x19,0x1b40,0x265f);
    ci_tlv_pair(&b,0x1b,0x1488,lastRoute);
    ci_tlv_pair(&b,0x1c,0x15c8,lastRoute);
    ci_tlv_u32(&b,0x1d,0x1288);
    ci_tlv_u32(&b,0x1e,0x1388);
    ci_tlv_u32(&b,0x1f,0x2868);
    ci_tlv_u32(&b,0x20,0x60);
    ci_tlv_u32(&b,0x21,0x3870);
    ci_tlv_u32(&b,0x22,0x20);
    return ci_finish(&b);
}
}
