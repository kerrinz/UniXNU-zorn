/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "ShengAudioReach.h"
#include "ShengGpr.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void check_gpr_hdr(const uint8_t *pkt, uint32_t len, uint32_t dst_port,
                          uint32_t token, uint32_t opcode) {
    GprPacket g;
    assert(len >= GPR_HEADER_BYTES && len <= GPR_MAX_PACKET);
    assert(gpr_decode(pkt, len, &g) == GprOk);
    assert(g.dst_domain == GPR_DOMAIN_ADSP);
    assert(g.src_domain == GPR_DOMAIN_APPS);
    assert(g.dst_port == dst_port);
    assert(g.token == token);
    assert(g.opcode == opcode);
}

static void test_voice_rx_stream_payload(uint32_t vsid) {
    uint8_t buf[1536];
    memset(buf, 0xaa, sizeof(buf));
    const uint32_t len = ar_build_voice_rx_stream_payload(buf, sizeof(buf), vsid);
    assert(len > 0 && len < sizeof(buf) && (len % 8u) == 0u);

    uint32_t off = 0;
    int saw_sg = 0, saw_cont = 0, saw_mods = 0, saw_mprop = 0;
    int saw_conn = 0, saw_ctrl = 0, saw_vcpm = 0;

    while (off < len) {
        assert(off + 16u <= len);
        const uint32_t iid = rd32(buf + off);
        const uint32_t pid = rd32(buf + off + 4);
        const uint32_t psz = rd32(buf + off + 8);
        const uint32_t err = rd32(buf + off + 12);
        assert(err == 0u);
        assert((psz % 8u) == 0u);
        assert(off + 16u + psz <= len);
        const uint8_t *b = buf + off + 16u;

        if (pid == 0x08001001u) { /* PARAM_SG_CONFIG */
            assert(iid == AR_APM_IID);
            assert(rd32(b) == 2u);
            assert(rd32(b + 4) == AR_SG_VOICE_RX_STRM);
            assert(rd32(b + 8) == 4u);
            assert(rd32(b + 12) == 0x0800100Eu && rd32(b + 20) == 1u); /* LOW_POWER */
            assert(rd32(b + 24) == 0x0800100Fu && rd32(b + 32) == 2u); /* DIR_RX */
            assert(rd32(b + 36) == 0x08001010u && rd32(b + 44) == 3u); /* VOICE_CALL */
            assert(rd32(b + 48) == 0x080010CCu && rd32(b + 56) == 0xFFFFFFFFu); /* VSID_DONT_CARE */
            assert(rd32(b + 60) == AR_SG_VOICE_RX_PP);
            assert(rd32(b + 64) == 4u);
            assert(rd32(b + 68) == 0x0800100Eu && rd32(b + 76) == 1u); /* LOW_POWER */
            assert(rd32(b + 80) == 0x0800100Fu && rd32(b + 88) == 2u); /* DIR_RX */
            assert(rd32(b + 92) == 0x08001010u && rd32(b + 100) == 3u); /* VOICE_CALL */
            assert(rd32(b + 104) == 0x080010CCu && rd32(b + 112) == 0xFFFFFFFFu); /* VSID_DONT_CARE */
            saw_sg = 1;
        } else if (pid == 0x08001000u) { /* PARAM_CONTAINER_CONFIG */
            assert(iid == AR_APM_IID);
            assert(rd32(b) == 2u);
            /* Container 1: AR_SG_VOICE_RX_STRM (GC, POS_STREAM=1, STACK=16000) */
            assert(rd32(b + 4) == AR_SG_VOICE_RX_STRM && rd32(b + 8) == 7u);
            assert(rd32(b + 12) == 0x08001011u && rd32(b + 24) == 0x0B001001u);
            assert(rd32(b + 28) == 0x08001012u && rd32(b + 36) == 1u);
            assert(rd32(b + 40) == 0x08001013u && rd32(b + 48) == 16000u);
            assert(rd32(b + 64) == 0x080010CBu && rd32(b + 72) == 0xFFFFFFFFu);
            assert(rd32(b + 76) == 0x08001174u && rd32(b + 84) == 1u);
            assert(rd32(b + 88) == 0x0800124Du && rd32(b + 96) == 1u);
            /* Container 2: AR_SG_VOICE_RX_PP (PP, POS_PER_STR_PER_DEV=3, STACK=6144) */
            const uint8_t *c2 = b + 100u;
            assert(rd32(c2 + 0) == AR_SG_VOICE_RX_PP && rd32(c2 + 4) == 7u);
            assert(rd32(c2 + 8) == 0x08001011u && rd32(c2 + 20) == 0x0B001000u);
            assert(rd32(c2 + 24) == 0x08001012u && rd32(c2 + 32) == 3u);
            assert(rd32(c2 + 36) == 0x08001013u && rd32(c2 + 44) == 6144u);
            assert(rd32(c2 + 60) == 0x080010CBu && rd32(c2 + 68) == 0xFFFFFFFFu);
            assert(rd32(c2 + 72) == 0x08001174u && rd32(c2 + 80) == 1u);
            assert(rd32(c2 + 84) == 0x0800124Du && rd32(c2 + 92) == 1u);
            saw_cont = 1;
        } else if (pid == 0x08001002u) { /* PARAM_MODULE_LIST */
            assert(iid == AR_APM_IID);
            assert(rd32(b) == 2u);
            assert(rd32(b + 4) == AR_SG_VOICE_RX_STRM && rd32(b + 8) == AR_SG_VOICE_RX_STRM && rd32(b + 12) == 2u);
            assert(rd32(b + 16) == AR_MOD_VOICE_RX_MBOX && rd32(b + 20) == AR_IID_VOICE_RX_MBOX);
            assert(rd32(b + 24) == AR_MOD_VOC_DEC && rd32(b + 28) == AR_IID_VOICE_DEC);
            assert(rd32(b + 32) == AR_SG_VOICE_RX_PP && rd32(b + 36) == AR_SG_VOICE_RX_PP && rd32(b + 40) == 4u);
            assert(rd32(b + 44) == AR_MOD_MFC && rd32(b + 48) == AR_IID_VOICE_MFC);
            assert(rd32(b + 52) == AR_MOD_SAMPLE_SLIP && rd32(b + 56) == AR_IID_VOICE_SS);
            assert(rd32(b + 60) == AR_MOD_GAIN && rd32(b + 64) == AR_IID_VOICE_GAIN);
            assert(rd32(b + 68) == AR_MOD_SPLITTER && rd32(b + 72) == AR_IID_VOICE_SPLITTER);
            saw_mods = 1;
        } else if (pid == 0x08001003u) { /* PARAM_MODULE_PROP */
            assert(iid == AR_APM_IID && rd32(b) == 6u);
            saw_mprop = 1;
        } else if (pid == 0x08001004u) { /* PARAM_MODULE_CONN */
            assert(iid == AR_APM_IID && rd32(b) == 6u);
            /* K80 ACDB order: RX_MBOX:3 -> VOC_DEC:2 -> MFC:2 -> SAMPLE_SLIP:2 -> GAIN:2 -> SPLITTER:2 -> TRM:2 */
            assert(rd32(b + 4) == AR_IID_VOICE_RX_MBOX && rd32(b + 8) == 3u &&
                   rd32(b + 12) == AR_IID_VOICE_DEC && rd32(b + 16) == 2u);
            assert(rd32(b + 20) == AR_IID_VOICE_DEC && rd32(b + 24) == 1u &&
                   rd32(b + 28) == AR_IID_VOICE_MFC && rd32(b + 32) == 2u);
            assert(rd32(b + 36) == AR_IID_VOICE_MFC && rd32(b + 40) == 1u &&
                   rd32(b + 44) == AR_IID_VOICE_SS && rd32(b + 48) == 2u);
            assert(rd32(b + 52) == AR_IID_VOICE_SS && rd32(b + 56) == 1u &&
                   rd32(b + 60) == AR_IID_VOICE_GAIN && rd32(b + 64) == 2u);
            assert(rd32(b + 68) == AR_IID_VOICE_GAIN && rd32(b + 72) == 1u &&
                   rd32(b + 76) == AR_IID_VOICE_SPLITTER && rd32(b + 80) == 2u);
            assert(rd32(b + 84) == AR_IID_VOICE_SPLITTER && rd32(b + 88) == 1u &&
                   rd32(b + 92) == AR_IID_VOICE_TRM && rd32(b + 96) == 2u);
            saw_conn = 1;
        } else if (pid == 0x08001061u) { /* APM_PARAM_ID_MODULE_CTRL_LINK_CFG */
            assert(iid == AR_APM_IID && rd32(b) == 3u);
            /* Link 1: TDM <-> RX_MBOX (0x08001089) */
            assert(rd32(b + 4) == AR_IID_VOICE_TDM && rd32(b + 8) == 0x80000002u);
            assert(rd32(b + 12) == AR_IID_VOICE_RX_MBOX && rd32(b + 16) == 0x80000000u);
            assert(rd32(b + 20) == 2u);
            assert(rd32(b + 24) == 0x08001062u && rd32(b + 36) == 0x08001089u);
            assert(rd32(b + 40) == 0x0800136Fu && rd32(b + 48) == 1u);
            /* Link 2: RX_MBOX <-> SAMPLE_SLIP (0x080010C2) */
            assert(rd32(b + 52) == AR_IID_VOICE_RX_MBOX && rd32(b + 56) == 0x80000004u);
            assert(rd32(b + 60) == AR_IID_VOICE_SS && rd32(b + 64) == 0xC0000001u);
            assert(rd32(b + 68) == 2u);
            assert(rd32(b + 72) == 0x08001062u && rd32(b + 84) == 0x080010C2u);
            assert(rd32(b + 88) == 0x0800136Fu && rd32(b + 96) == 1u);
            /* Link 3: TDM <-> SAMPLE_SLIP (0x080010C2) */
            assert(rd32(b + 100) == AR_IID_VOICE_TDM && rd32(b + 104) == 0x80000003u);
            assert(rd32(b + 108) == AR_IID_VOICE_SS && rd32(b + 112) == 0xC0000003u);
            assert(rd32(b + 116) == 2u);
            assert(rd32(b + 120) == 0x08001062u && rd32(b + 132) == 0x080010C2u);
            assert(rd32(b + 136) == 0x0800136Fu && rd32(b + 144) == 1u);
            saw_ctrl = 1;
        } else if (pid == 0x08001162u) { /* VCPM_PARAM_ID_VOICE_CONFIG */
            assert(iid == AR_VCPM_IID);
            assert(rd32(b) == 1u && rd32(b + 4) == AR_SG_VOICE_RX_STRM && rd32(b + 8) == 1u);
            assert(rd32(b + 12) == 0x080011B2u && rd32(b + 16) == 20u && rd32(b + 20) == 2u);
            assert(rd32(b + 24) == 0x0800117Bu && rd32(b + 28) == AR_IID_VOICE_DEC);
            assert(rd32(b + 32) == 0x0800117Cu && rd32(b + 36) == AR_IID_VOICE_RX_MBOX);
            saw_vcpm = 1;
        } else {
            assert(0 && "unexpected param id");
        }
        off += 16u + psz;
    }

    assert(saw_sg && saw_cont && saw_mods && saw_mprop && saw_conn && saw_ctrl && saw_vcpm);
    assert(ar_build_voice_rx_stream_payload(buf, 32u, vsid) == 0u);
}

int main(void) {
    uint8_t pkt[GPR_MAX_PACKET];
    const ArFormat fmt = { 48000u, 32u, 2u };

    uint32_t len = ar_open_voice_rx_dev(pkt, sizeof(pkt), 0x2001u, 11u);
    check_gpr_hdr(pkt, len, AR_APM_IID, 11u, AR_OP_GRAPH_OPEN);
    {
        uint32_t off = GPR_HEADER_BYTES + 16u;
        int saw_dev_cont = 0, saw_dev_mods = 0, saw_dev_conn = 0;
        while (off < len) {
            const uint32_t pid = rd32(pkt + off + 4);
            const uint32_t psz = rd32(pkt + off + 8);
            const uint8_t *b = pkt + off + 16u;
            assert((psz % 8u) == 0u && off + 16u + psz <= len);
            if (pid == 0x08001000u) {
                assert(rd32(b) == 1u && rd32(b + 4) == AR_SG_VOICE_RX_DEV && rd32(b + 8) == 7u);
                assert(rd32(b + 28) == 0x08001012u && rd32(b + 36) == 4u); /* POS_GLOBAL_DEV */
                assert(rd32(b + 40) == 0x08001013u && rd32(b + 48) == 4096u);
                assert(rd32(b + 52) == 0x08001014u && rd32(b + 60) == 2u); /* DOMAIN_ADSP */
                assert(rd32(b + 64) == 0x080010CBu && rd32(b + 72) == 0xFFFFFFFFu);
                assert(rd32(b + 76) == 0x08001174u && rd32(b + 84) == 1u);
                assert(rd32(b + 88) == 0x0800124Du && rd32(b + 96) == 1u);
                saw_dev_cont = 1;
            } else if (pid == 0x08001002u) {
                assert(rd32(b + 12) == 2u);
                assert(rd32(b + 16) == AR_MOD_TRM && rd32(b + 20) == AR_IID_VOICE_TRM);
                assert(rd32(b + 24) == AR_MOD_TDM_SINK && rd32(b + 28) == AR_IID_VOICE_TDM);
                saw_dev_mods = 1;
            } else if (pid == 0x08001004u) {
                assert(rd32(b) == 1u);
                assert(rd32(b + 4) == AR_IID_VOICE_TRM && rd32(b + 8) == 1u &&
                       rd32(b + 12) == AR_IID_VOICE_TDM && rd32(b + 16) == 2u);
                saw_dev_conn = 1;
            }
            off += 16u + psz;
        }
        assert(saw_dev_cont && saw_dev_mods && saw_dev_conn);
        printf("ar_open_voice_rx_dev len=%u (max=%u)\n", len, (unsigned)GPR_MAX_PACKET);
    }

    len = ar_config_voice_rx_dev(pkt, sizeof(pkt), 0x2001u, 12u, &fmt, 2u, 1u, 1u);
    check_gpr_hdr(pkt, len, AR_APM_IID, 12u, AR_OP_SET_CFG);

    test_voice_rx_stream_payload(AR_VSID_SIM1);
    test_voice_rx_stream_payload(AR_VSID_SIM2);

    const uint64_t dsp_addr = 0x1d0004000ULL;
    len = ar_open_oob(pkt, sizeof(pkt), 0x2001u, 13u, dsp_addr, 0x12345678u, 512u);
    check_gpr_hdr(pkt, len, AR_APM_IID, 13u, AR_OP_GRAPH_OPEN);
    assert(len == GPR_HEADER_BYTES + 16u);
    /* Exact apm_cmd_header_t field order: lsw, msw, mem_map_handle, payload_size */
    assert(rd32(pkt + GPR_HEADER_BYTES + 0) == 0xd0004000u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 4) == 0x00000001u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 8) == 0x12345678u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 12) == 512u);
    assert(ar_open_oob(pkt, sizeof(pkt), 0x2001u, 13u, dsp_addr + 4u, 1u, 512u) == 0u);
    assert(ar_open_oob(pkt, sizeof(pkt), 0x2001u, 13u, dsp_addr, 0u, 512u) == 0u);

    /* Gain clamping check: 0x2000 (100%) must clamp to AR_GAIN_Q13_30PCT (0x099A) */
    len = ar_config_voice_rx_stream(pkt, sizeof(pkt), 0x2001u, 14u, &fmt, 0x2000u);
    check_gpr_hdr(pkt, len, AR_APM_IID, 14u, AR_OP_SET_CFG);
    const uint32_t mfc_off = GPR_HEADER_BYTES + 16u;
    assert(rd32(pkt + mfc_off + 0) == AR_IID_VOICE_MFC);
    assert(rd32(pkt + mfc_off + 4) == 0x08001024u);
    assert(rd32(pkt + mfc_off + 16) == 48000u);
    assert(rd16(pkt + mfc_off + 20) == 32u);
    assert(rd16(pkt + mfc_off + 22) == 2u);
    assert(rd16(pkt + mfc_off + 24) == 1u && rd16(pkt + mfc_off + 26) == 2u);
    const uint32_t mfc_psz = rd32(pkt + mfc_off + 8);
    const uint32_t gain_off = mfc_off + 16u + mfc_psz;
    assert(rd32(pkt + gain_off + 0) == AR_IID_VOICE_GAIN);
    assert(rd32(pkt + gain_off + 4) == 0x08001006u);
    assert(rd16(pkt + gain_off + 16) == AR_GAIN_Q13_30PCT);
    assert(rd16(pkt + gain_off + 18) == 0u);
    const uint32_t gain_en_off = gain_off + 16u + rd32(pkt + gain_off + 8);
    assert(rd32(pkt + gain_en_off + 0) == AR_IID_VOICE_GAIN);
    assert(rd32(pkt + gain_en_off + 4) == AR_PARAM_MODULE_ENABLE);
    assert(rd32(pkt + gain_en_off + 16) == 1u);

    const uint32_t sgs[2] = { AR_SG_VOICE_RX_DEV, AR_SG_VOICE_RX_STRM };
    len = ar_graph_command_list(pkt, sizeof(pkt), 0x2001u, 15u, AR_OP_GRAPH_PREPARE, sgs, 2u);
    check_gpr_hdr(pkt, len, AR_APM_IID, 15u, AR_OP_GRAPH_PREPARE);
    assert(rd32(pkt + GPR_HEADER_BYTES + 32) == 2u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 36) == AR_SG_VOICE_RX_DEV);
    assert(rd32(pkt + GPR_HEADER_BYTES + 40) == AR_SG_VOICE_RX_STRM);

    /* VCPM session config (VSID, TX_DEV_PP_CHANNEL_INFO, NUM_VOL_STEPS, CAL_KEYS, TTY_MODE) */
    len = ar_config_voice_vcpm(pkt, sizeof(pkt), 0x2001u, 16u, AR_VSID_SIM1);
    check_gpr_hdr(pkt, len, AR_APM_IID, 16u, AR_OP_SET_CFG);
    {
        uint32_t off = GPR_HEADER_BYTES + 16u;
        int saw_vsid = 0, saw_txch = 0, saw_steps = 0, saw_ckv = 0, saw_tty = 0;
        int first_pid = 1;
        while (off < len) {
            const uint32_t iid = rd32(pkt + off);
            const uint32_t pid = rd32(pkt + off + 4);
            const uint32_t psz = rd32(pkt + off + 8);
            const uint8_t *b = pkt + off + 16u;
            assert(iid == AR_VCPM_IID);
            assert(rd32(pkt + off + 12) == 0u);
            assert((psz % 8u) == 0u);
            if (first_pid) { assert(pid == 0x080011BCu); first_pid = 0; }
            if (pid == 0x080011BCu) {
                assert(rd32(b) == AR_VSID_SIM1);
                saw_vsid = 1;
            } else if (pid == 0x08001310u) {
                assert(rd32(b) == AR_VSID_SIM1 && rd32(b + 4) == 1u);
                saw_txch = 1;
            } else if (pid == 0x0800116Cu) {
                assert(rd32(b) == AR_VSID_SIM1 && rd32(b + 4) == 6u);
                saw_steps = 1;
            } else if (pid == 0x0800116Bu) {
                assert(rd32(b) == AR_VSID_SIM1 && rd32(b + 4) == 3u);
                assert(rd32(b + 8) == 0x08001166u && rd32(b + 12) == 0u);
                assert(rd32(b + 16) == 0x080011B6u && rd32(b + 20) == 0u);
                assert(rd32(b + 24) == 0x08001167u && rd32(b + 28) == 0u);
                saw_ckv = 1;
            } else if (pid == 0x080011E4u) {
                assert(rd32(b) == AR_VSID_SIM1 && rd32(b + 4) == 0u);
                saw_tty = 1;
            } else {
                assert(0 && "unexpected VCPM param id");
            }
            off += 16u + psz;
        }
        assert(saw_vsid && saw_txch && saw_steps && saw_ckv && saw_tty);
    }

    /* Register module event (EVENT_ID_VOCODER_OPERATING_MODE) */
    len = ar_register_module_event(pkt, sizeof(pkt), 0x2001u, 20u, AR_IID_VOICE_DEC, AR_EVENT_VOCODER_OPERATING_MODE, 1u);
    check_gpr_hdr(pkt, len, AR_APM_IID, 20u, AR_OP_REGISTER_MODULE_EVENTS);
    assert(len == GPR_HEADER_BYTES + 16u + 24u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 12) == 24u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 16) == AR_IID_VOICE_DEC);
    assert(rd32(pkt + GPR_HEADER_BYTES + 20) == AR_EVENT_VOCODER_OPERATING_MODE);
    assert(rd32(pkt + GPR_HEADER_BYTES + 24) == 1u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 28) == 0u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 32) == 0u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 36) == 0u);

    /* VCPM active cal keys query */
    len = ar_get_vcpm_active_cal_keys(pkt, sizeof(pkt), 0x2001u, 17u, AR_SG_VOICE_RX_STRM, 4u);
    check_gpr_hdr(pkt, len, AR_APM_IID, 17u, AR_OP_GET_CFG);
    assert(rd32(pkt + GPR_HEADER_BYTES + 16) == AR_VCPM_IID);
    assert(rd32(pkt + GPR_HEADER_BYTES + 20) == 0x080011C1u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 32) == AR_SG_VOICE_RX_STRM);
    assert(rd32(pkt + GPR_HEADER_BYTES + 36) == 4u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 40) == 0u);

    /* APM_PARAM_ID_PATH_DELAY query */
    len = ar_get_path_delay(pkt, sizeof(pkt), 0x2001u, 21u, AR_IID_VOICE_RX_MBOX, AR_IID_VOICE_TDM);
    check_gpr_hdr(pkt, len, AR_APM_IID, 21u, AR_OP_GET_CFG);
    assert(rd32(pkt + GPR_HEADER_BYTES + 16) == AR_APM_IID);
    assert(rd32(pkt + GPR_HEADER_BYTES + 20) == 0x08001119u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 24) == 24u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 32) == 1u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 36) == AR_IID_VOICE_RX_MBOX);
    assert(rd32(pkt + GPR_HEADER_BYTES + 40) == 0u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 44) == AR_IID_VOICE_TDM);
    assert(rd32(pkt + GPR_HEADER_BYTES + 48) == 0u);
    assert(rd32(pkt + GPR_HEADER_BYTES + 52) == 0u);

    /* Voice TX dev subgraph (CODEC_DMA_SOURCE / MIC_DMA) */
    {
        len = ar_open_voice_tx_dev(pkt, sizeof(pkt), 0x2001u, 17u);
        check_gpr_hdr(pkt, len, AR_APM_IID, 17u, AR_OP_GRAPH_OPEN);
        uint32_t off = GPR_HEADER_BYTES + 16u;
        int saw_sg = 0, saw_cont = 0, saw_mods = 0, saw_mprop = 0;
        while (off < len) {
            const uint32_t pid = rd32(pkt + off + 4);
            const uint32_t psz = rd32(pkt + off + 8);
            const uint8_t *b = pkt + off + 16u;
            assert((psz % 8u) == 0u && off + 16u + psz <= len);
            if (pid == 0x08001001u) {
                assert(rd32(b) == 1u && rd32(b + 4) == AR_SG_VOICE_TX_DEV && rd32(b + 8) == 3u);
                assert(rd32(b + 12) == 0x0800100Eu && rd32(b + 20) == 2u); /* LOW_LATENCY */
                assert(rd32(b + 24) == 0x0800100Fu && rd32(b + 32) == 1u); /* DIR_TX */
                assert(rd32(b + 36) == 0x08001010u && rd32(b + 44) == 0xFFFFFFFFu);
                saw_sg = 1;
            } else if (pid == 0x08001000u) {
                assert(rd32(b) == 1u && rd32(b + 4) == AR_SG_VOICE_TX_DEV && rd32(b + 8) == 7u);
                assert(rd32(b + 28) == 0x08001012u && rd32(b + 36) == 4u); /* POS_GLOBAL_DEV */
                assert(rd32(b + 64) == 0x080010CBu && rd32(b + 72) == 0xFFFFFFFFu);
                assert(rd32(b + 76) == 0x08001174u && rd32(b + 84) == 1u);
                assert(rd32(b + 88) == 0x0800124Du && rd32(b + 96) == 1u);
                saw_cont = 1;
            } else if (pid == 0x08001002u) {
                assert(rd32(b + 12) == 1u);
                assert(rd32(b + 16) == AR_MOD_CODEC_DMA_SOURCE && rd32(b + 20) == AR_IID_MIC_DMA);
                saw_mods = 1;
            } else if (pid == 0x08001003u) {
                assert(rd32(b) == 1u && rd32(b + 20) == 0u && rd32(b + 24) == 1u);
                saw_mprop = 1;
            } else {
                assert(0 && "unexpected tx dev param id");
            }
            off += 16u + psz;
        }
        assert(saw_sg && saw_cont && saw_mods && saw_mprop);
        printf("ar_open_voice_tx_dev len=%u (max=%u)\n", len, (unsigned)GPR_MAX_PACKET);
    }

    /* Voice TX stream OOB payload: K80 ACDB 2-SG (TX_PP: MFC -> SMART_SYNC, TX_STRM: VOC_ENC -> TX_MBOX) + drift link */
    {
        uint8_t txbuf[1536];
        memset(txbuf, 0x55, sizeof(txbuf));
        const uint32_t tlen = ar_build_voice_tx_stream_payload(txbuf, sizeof(txbuf), AR_VSID_SIM1);
        assert(tlen > 0 && tlen < sizeof(txbuf) && (tlen % 8u) == 0u);
        uint32_t off = 0;
        int saw_sg = 0, saw_cont = 0, saw_mods = 0, saw_mprop = 0, saw_conn = 0, saw_ctrl = 0, saw_vcpm = 0;
        while (off < tlen) {
            const uint32_t iid = rd32(txbuf + off);
            const uint32_t pid = rd32(txbuf + off + 4);
            const uint32_t psz = rd32(txbuf + off + 8);
            const uint8_t *b = txbuf + off + 16u;
            assert((psz % 8u) == 0u && off + 16u + psz <= tlen);
            if (pid == 0x08001001u) {
                assert(iid == AR_APM_IID && rd32(b) == 2u);
                assert(rd32(b + 4) == AR_SG_VOICE_TX_PP && rd32(b + 32) == 1u && rd32(b + 44) == 3u && rd32(b + 56) == 0xFFFFFFFFu);
                assert(rd32(b + 60) == AR_SG_VOICE_TX_STRM && rd32(b + 88) == 1u && rd32(b + 100) == 3u && rd32(b + 112) == 0xFFFFFFFFu);
                saw_sg = 1;
            } else if (pid == 0x08001000u) {
                assert(iid == AR_APM_IID && rd32(b) == 2u);
                assert(rd32(b + 4) == AR_SG_VOICE_TX_PP && rd32(b + 8) == 7u);
                assert(rd32(b + 12) == 0x08001011u && rd32(b + 24) == 0x0B001000u); /* CONTAINER_PP */
                assert(rd32(b + 28) == 0x08001012u && rd32(b + 36) == 3u); /* POS_PER_STR_PER_DEV */
                assert(rd32(b + 40) == 0x08001013u && rd32(b + 48) == 4096u);
                const uint8_t *c2 = b + 100u;
                assert(rd32(c2 + 0) == AR_SG_VOICE_TX_STRM && rd32(c2 + 4) == 7u);
                assert(rd32(c2 + 8) == 0x08001011u && rd32(c2 + 20) == 0x0B001001u); /* CONTAINER_GC */
                assert(rd32(c2 + 24) == 0x08001012u && rd32(c2 + 32) == 1u); /* POS_STREAM */
                assert(rd32(c2 + 36) == 0x08001013u && rd32(c2 + 44) == 16000u);
                saw_cont = 1;
            } else if (pid == 0x08001002u) {
                assert(iid == AR_APM_IID && rd32(b) == 2u);
                assert(rd32(b + 4) == AR_SG_VOICE_TX_PP && rd32(b + 8) == AR_SG_VOICE_TX_PP && rd32(b + 12) == 2u);
                assert(rd32(b + 16) == AR_MOD_MFC && rd32(b + 20) == AR_IID_VOICE_TX_MFC);
                assert(rd32(b + 24) == AR_MOD_SMART_SYNC && rd32(b + 28) == AR_IID_VOICE_SMART_SYNC);
                assert(rd32(b + 32) == AR_SG_VOICE_TX_STRM && rd32(b + 36) == AR_SG_VOICE_TX_STRM && rd32(b + 40) == 2u);
                assert(rd32(b + 44) == AR_MOD_VOC_ENC && rd32(b + 48) == AR_IID_VOICE_ENC);
                assert(rd32(b + 52) == AR_MOD_VOICE_TX_MBOX && rd32(b + 56) == AR_IID_VOICE_TX_MBOX);
                saw_mods = 1;
            } else if (pid == 0x08001003u) {
                assert(iid == AR_APM_IID && rd32(b) == 4u);
                saw_mprop = 1;
            } else if (pid == 0x08001004u) {
                assert(iid == AR_APM_IID && rd32(b) == 4u);
                assert(rd32(b + 4) == AR_IID_MIC_DMA && rd32(b + 8) == 1u &&
                       rd32(b + 12) == AR_IID_VOICE_TX_MFC && rd32(b + 16) == 2u);
                assert(rd32(b + 20) == AR_IID_VOICE_TX_MFC && rd32(b + 24) == 1u &&
                       rd32(b + 28) == AR_IID_VOICE_SMART_SYNC && rd32(b + 32) == 2u);
                assert(rd32(b + 36) == AR_IID_VOICE_SMART_SYNC && rd32(b + 40) == 1u &&
                       rd32(b + 44) == AR_IID_VOICE_ENC && rd32(b + 48) == 2u);
                assert(rd32(b + 52) == AR_IID_VOICE_ENC && rd32(b + 56) == 1u &&
                       rd32(b + 60) == AR_IID_VOICE_TX_MBOX && rd32(b + 64) == 4u);
                saw_conn = 1;
            } else if (pid == 0x08001061u) {
                assert(iid == AR_APM_IID && rd32(b) == 1u);
                assert(rd32(b + 4) == AR_IID_MIC_DMA && rd32(b + 8) == 0x80000009u);
                assert(rd32(b + 12) == AR_IID_VOICE_TX_MBOX && rd32(b + 16) == 0x80000005u);
                assert(rd32(b + 20) == 2u);
                assert(rd32(b + 24) == 0x08001062u && rd32(b + 36) == 0x08001089u);
                assert(rd32(b + 40) == 0x0800136Fu && rd32(b + 48) == 1u);
                saw_ctrl = 1;
            } else if (pid == 0x08001162u) {
                assert(iid == AR_VCPM_IID && rd32(b) == 2u);
                assert(rd32(b + 4) == AR_SG_VOICE_TX_PP && rd32(b + 8) == 1u);
                assert(rd32(b + 12) == 0x080011B2u && rd32(b + 16) == 12u && rd32(b + 20) == 1u);
                assert(rd32(b + 24) == 0x080011ADu && rd32(b + 28) == AR_IID_VOICE_SMART_SYNC);
                assert(rd32(b + 32) == AR_SG_VOICE_TX_STRM && rd32(b + 36) == 1u);
                assert(rd32(b + 40) == 0x080011B2u && rd32(b + 44) == 20u && rd32(b + 48) == 2u);
                assert(rd32(b + 52) == 0x08001177u && rd32(b + 56) == AR_IID_VOICE_ENC);
                assert(rd32(b + 60) == 0x08001178u && rd32(b + 64) == AR_IID_VOICE_TX_MBOX);
                saw_vcpm = 1;
            } else {
                assert(0 && "unexpected tx param id");
            }
            off += 16u + psz;
        }
        assert(saw_sg && saw_cont && saw_mods && saw_mprop && saw_conn && saw_ctrl && saw_vcpm);
    }

    /* Voice TX stream (TX_MFC output media fmt) & shmem config + ar_write_to / ar_write dst port check */
    {
        const ArFormat tx_fmt = { 16000u, 16u, 1u };
        len = ar_config_voice_tx_stream(pkt, sizeof(pkt), 0x2001u, 18u, &tx_fmt);
        check_gpr_hdr(pkt, len, AR_APM_IID, 18u, AR_OP_SET_CFG);
        const uint32_t m_off = GPR_HEADER_BYTES + 16u;
        assert(rd32(pkt + m_off + 0) == AR_IID_VOICE_TX_MFC);
        assert(rd32(pkt + m_off + 4) == AR_PARAM_MFC_OUTPUT_MEDIA_FMT);
        assert(rd32(pkt + m_off + 16) == 16000u);
        assert(rd16(pkt + m_off + 20) == 16u);
        assert(rd16(pkt + m_off + 22) == 1u);
        assert(rd16(pkt + m_off + 24) == 1u);
        len = ar_config_voice_tx_shmem(pkt, sizeof(pkt), 0x2001u, 19u, &tx_fmt);
        check_gpr_hdr(pkt, len, AR_IID_VOICE_TX_SHMEM, 19u, AR_OP_SET_CFG);

        len = ar_write_to(pkt, sizeof(pkt), 0x2001u, 27u, AR_IID_VOICE_TX_SHMEM, dsp_addr + 8192u, 0x12345678u, 640u);
        check_gpr_hdr(pkt, len, AR_IID_VOICE_TX_SHMEM, 27u, AR_OP_WRITE);
        assert(rd32(pkt + GPR_HEADER_BYTES + 12) == 640u);

        len = ar_write(pkt, sizeof(pkt), 0x2001u, 28u, dsp_addr, 0x12345678u, 3840u);
        check_gpr_hdr(pkt, len, AR_IID_PLAY_SHMEM, 28u, AR_OP_WRITE);
        assert(rd32(pkt + GPR_HEADER_BYTES + 12) == 3840u);
    }

    /* Parse AR_OP_RSP_GET_CFG for VCPM_PARAM_ID_ACTIVE_CAL_KEYS */
    {
        uint8_t rsp_payload[48];
        memset(rsp_payload, 0, sizeof(rsp_payload));
        const uint32_t words[12] = {
            0u, AR_VCPM_IID, 0x080011C1u, 28u, 0u,
            AR_SG_VOICE_RX_STRM, 4u, 2u,
            0x08001164u, 0x0800116Au,
            0x08001165u, 16000u
        };
        for (unsigned i = 0; i < 12u; ++i) {
            rsp_payload[i * 4u + 0] = (uint8_t)words[i];
            rsp_payload[i * 4u + 1] = (uint8_t)(words[i] >> 8);
            rsp_payload[i * 4u + 2] = (uint8_t)(words[i] >> 16);
            rsp_payload[i * 4u + 3] = (uint8_t)(words[i] >> 24);
        }
        GprPacket g = {0};
        g.dst_domain = GPR_DOMAIN_APPS;
        g.src_domain = GPR_DOMAIN_ADSP;
        g.src_port = AR_APM_IID;
        g.dst_port = 0x2001u;
        g.token = 17u;
        g.opcode = AR_OP_RSP_GET_CFG;
        uint8_t wire[GPR_MAX_PACKET];
        const uint32_t wlen = gpr_encode(wire, sizeof(wire), &g, rsp_payload, sizeof(rsp_payload));
        ArAnswer ans;
        assert(ar_parse(wire, wlen, &ans) == ArGetCfgRsp);
        assert(ans.status == 0u && ans.param_err == 0u && ans.cfg_count == 2u);
        assert(ans.cfg_keys[0] == 0x08001164u && ans.cfg_vals[0] == 0x0800116Au);
        assert(ans.cfg_keys[1] == 0x08001165u && ans.cfg_vals[1] == 16000u);
    }

    /* Parse AR_OP_RSP_GET_CFG for APM_PARAM_ID_PATH_DELAY */
    {
        uint8_t rsp_payload[44];
        memset(rsp_payload, 0, sizeof(rsp_payload));
        const uint32_t words[11] = {
            0u, AR_APM_IID, 0x08001119u, 24u, 0u,
            1u, AR_IID_VOICE_RX_MBOX, 3u, AR_IID_VOICE_TDM, 2u, 23450u
        };
        for (unsigned i = 0; i < 11u; ++i) {
            rsp_payload[i * 4u + 0] = (uint8_t)words[i];
            rsp_payload[i * 4u + 1] = (uint8_t)(words[i] >> 8);
            rsp_payload[i * 4u + 2] = (uint8_t)(words[i] >> 16);
            rsp_payload[i * 4u + 3] = (uint8_t)(words[i] >> 24);
        }
        GprPacket g = {0};
        g.dst_domain = GPR_DOMAIN_APPS;
        g.src_domain = GPR_DOMAIN_ADSP;
        g.src_port = AR_APM_IID;
        g.dst_port = 0x2001u;
        g.token = 21u;
        g.opcode = AR_OP_RSP_GET_CFG;
        uint8_t wire[GPR_MAX_PACKET];
        const uint32_t wlen = gpr_encode(wire, sizeof(wire), &g, rsp_payload, sizeof(rsp_payload));
        ArAnswer ans;
        assert(ar_parse(wire, wlen, &ans) == ArGetCfgRsp);
        assert(ans.status == 0u && ans.param_err == 0u && ans.cfg_count == 1u);
        assert(ans.cfg_keys[0] == 3u && ans.cfg_keys[1] == 2u && ans.cfg_vals[0] == 23450u);
    }

    /* Voice RX tap subgraph (in-band GRAPH_OPEN + capture config + ar_read) */
    {
        len = ar_open_voice_tap(pkt, sizeof(pkt), 0x2001u, 22u);
        assert(len > 0u && len <= GPR_MAX_PACKET);
        check_gpr_hdr(pkt, len, AR_APM_IID, 22u, AR_OP_GRAPH_OPEN);
        uint32_t off = GPR_HEADER_BYTES + 16u;
        int saw_sg = 0, saw_cont = 0, saw_mods = 0, saw_conn = 0;
        while (off < len) {
            const uint32_t pid = rd32(pkt + off + 4);
            const uint32_t psz = rd32(pkt + off + 8);
            const uint8_t *b = pkt + off + 16u;
            assert((psz % 8u) == 0u && off + 16u + psz <= len);
            if (pid == 0x08001001u) {
                assert(rd32(b) == 1u && rd32(b + 4) == AR_SG_VOICE_TAP);
                saw_sg = 1;
            } else if (pid == 0x08001000u) {
                assert(rd32(b) == 1u && rd32(b + 4) == AR_SG_VOICE_TAP && rd32(b + 8) == 7u);
                saw_cont = 1;
            } else if (pid == 0x08001002u) {
                assert(rd32(b + 12) == 3u);
                assert(rd32(b + 16) == AR_MOD_PCM_CNV && rd32(b + 20) == AR_IID_CAP_CNV);
                assert(rd32(b + 24) == AR_MOD_PCM_ENC && rd32(b + 28) == AR_IID_CAP_ENC);
                assert(rd32(b + 32) == AR_MOD_RD_SHMEM && rd32(b + 36) == AR_IID_CAP_SHMEM);
                saw_mods = 1;
            } else if (pid == 0x08001004u) {
                assert(rd32(b) == 3u);
                assert(rd32(b + 4) == AR_IID_VOICE_SPLITTER && rd32(b + 8) == 3u &&
                       rd32(b + 12) == AR_IID_CAP_CNV && rd32(b + 16) == 2u);
                assert(rd32(b + 20) == AR_IID_CAP_CNV && rd32(b + 28) == AR_IID_CAP_ENC);
                assert(rd32(b + 36) == AR_IID_CAP_ENC && rd32(b + 44) == AR_IID_CAP_SHMEM);
                saw_conn = 1;
            }
            off += 16u + psz;
        }
        assert(saw_sg && saw_cont && saw_mods && saw_conn);

        const ArFormat tap_fmt = { 48000u, 16u, 2u };
        len = ar_config_capture_stream(pkt, sizeof(pkt), 0x2001u, 23u, &tap_fmt);
        check_gpr_hdr(pkt, len, AR_APM_IID, 23u, AR_OP_SET_CFG);

        len = ar_read(pkt, sizeof(pkt), 0x2001u, 24u, dsp_addr, 0x12345678u, 3840u);
        check_gpr_hdr(pkt, len, AR_IID_CAP_SHMEM, 24u, AR_OP_READ);
        assert(rd32(pkt + GPR_HEADER_BYTES + 12) == 3840u);
    }

    /* Generic u32 SET/GET_CFG helpers & AR_OP_RSP_GET_CFG fallback parsing */
    {
        len = ar_set_u32_param(pkt, sizeof(pkt), 0x2001u, 25u, AR_IID_VOICE_DEC, AR_PARAM_MODULE_ENABLE, 1u);
        check_gpr_hdr(pkt, len, AR_APM_IID, 25u, AR_OP_SET_CFG);
        assert(rd32(pkt + GPR_HEADER_BYTES + 16) == AR_IID_VOICE_DEC);
        assert(rd32(pkt + GPR_HEADER_BYTES + 20) == AR_PARAM_MODULE_ENABLE);
        assert(rd32(pkt + GPR_HEADER_BYTES + 32) == 1u);

        len = ar_get_u32_param(pkt, sizeof(pkt), 0x2001u, 26u, AR_IID_VOICE_DEC, AR_PARAM_MODULE_ENABLE, 1u);
        check_gpr_hdr(pkt, len, AR_APM_IID, 26u, AR_OP_GET_CFG);
        assert(rd32(pkt + GPR_HEADER_BYTES + 16) == AR_IID_VOICE_DEC);
        assert(rd32(pkt + GPR_HEADER_BYTES + 20) == AR_PARAM_MODULE_ENABLE);
        assert(rd32(pkt + GPR_HEADER_BYTES + 24) == 8u);

        uint8_t rsp_payload[24];
        memset(rsp_payload, 0, sizeof(rsp_payload));
        const uint32_t words[6] = { 0u, AR_IID_VOICE_DEC, AR_PARAM_MODULE_ENABLE, 4u, 0u, 1u };
        for (unsigned i = 0; i < 6u; ++i) {
            rsp_payload[i * 4u + 0] = (uint8_t)words[i];
            rsp_payload[i * 4u + 1] = (uint8_t)(words[i] >> 8);
            rsp_payload[i * 4u + 2] = (uint8_t)(words[i] >> 16);
            rsp_payload[i * 4u + 3] = (uint8_t)(words[i] >> 24);
        }
        GprPacket g = {0};
        g.dst_domain = GPR_DOMAIN_APPS;
        g.src_domain = GPR_DOMAIN_ADSP;
        g.src_port = AR_APM_IID;
        g.dst_port = 0x2001u;
        g.token = 26u;
        g.opcode = AR_OP_RSP_GET_CFG;
        uint8_t wire[GPR_MAX_PACKET];
        const uint32_t wlen = gpr_encode(wire, sizeof(wire), &g, rsp_payload, sizeof(rsp_payload));
        ArAnswer ans;
        assert(ar_parse(wire, wlen, &ans) == ArGetCfgRsp);
        assert(ans.status == 0u && ans.param_err == 0u && ans.cfg_count == 1u && ans.cfg_vals[0] == 1u);
    }

    /* AR_OP_READ_DONE: d+20 holds timestamp_lsw on SM8650 SPF, so offset must remain 0. */
    {
        uint8_t rsp_payload[24];
        const uint32_t words[6] = { 0u, 0xd0000000u, 0x00000001u, 0x12345678u, 960u, 0x045b853bu };
        for (unsigned i = 0; i < 6u; ++i) {
            rsp_payload[i * 4u + 0] = (uint8_t)words[i];
            rsp_payload[i * 4u + 1] = (uint8_t)(words[i] >> 8);
            rsp_payload[i * 4u + 2] = (uint8_t)(words[i] >> 16);
            rsp_payload[i * 4u + 3] = (uint8_t)(words[i] >> 24);
        }
        GprPacket g = {0};
        g.dst_domain = GPR_DOMAIN_APPS;
        g.src_domain = GPR_DOMAIN_ADSP;
        g.src_port = AR_IID_CAP_SHMEM;
        g.dst_port = 0x2001u;
        g.token = 27u;
        g.opcode = AR_OP_READ_DONE;
        uint8_t wire[GPR_MAX_PACKET];
        const uint32_t wlen = gpr_encode(wire, sizeof(wire), &g, rsp_payload, sizeof(rsp_payload));
        ArAnswer ans;
        assert(ar_parse(wire, wlen, &ans) == ArReadDone);
        assert(ans.status == 0u && ans.address == 0x1d0000000ULL && ans.handle == 0x12345678u);
        assert(ans.data_bytes == 960u && ans.offset == 0u);
    }

    printf("PASS zorn-audioreach-voice\n");
    return 0;
}
