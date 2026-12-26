/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "ShengAudioReach.h"
#include "ShengGpr.h"

#define PARAM_HEADER 16u
#define CMD_HEADER 16u
#define PARAM_SG_CONFIG 0x08001001u
#define PARAM_CONTAINER_CONFIG 0x08001000u
#define PARAM_MODULE_LIST 0x08001002u
#define PARAM_MODULE_PROP 0x08001003u
#define PARAM_MODULE_CONN 0x08001004u
#define PARAM_SG_LIST 0x08001005u
#define PROP_SG_PERF 0x0800100Eu
#define PROP_SG_DIRECTION 0x0800100Fu
#define PROP_SG_SCENARIO 0x08001010u
#define PROP_SG_VSID 0x080010CCu
#define PROP_CONT_CAPS 0x08001011u
#define PROP_CONT_POS 0x08001012u
#define PROP_CONT_STACK 0x08001013u
#define PROP_CONT_DOMAIN 0x08001014u
#define PROP_CONT_PARENT_ID 0x080010CBu
#define PROP_CONT_HEAP_ID 0x08001174u
#define PROP_CONT_PEER_HEAP_ID 0x0800124Du
#define VSID_DONT_CARE 0xFFFFFFFFu
#define PROP_PORT_INFO 0x08001015u
#define PARAM_GAIN 0x08001006u
#define PARAM_I2S_INTF 0x08001019u
#define PARAM_TDM_INTF 0x0800101Bu
#define PARAM_MFC_OUTPUT_MEDIA_FMT 0x08001024u
#define PARAM_HW_EP_MF 0x08001017u
#define PARAM_FRAME_SIZE_FACTOR 0x08001018u
#define PARAM_PCM_OUTPUT 0x08001008u
#define PARAM_MEDIA_FORMAT 0x0800100Cu
#define PARAM_CTRL_LINK_CFG 0x08001061u
#define PARAM_CTRL_LINK_INTENT 0x08001062u
#define PARAM_CTRL_LINK_HEAP 0x0800136Fu
#define PARAM_CODEC_DMA_INTF 0x08001063u
#define PARAM_TDM_LANE 0x0800106Au
#define PARAM_HW_EP_POWER_MODE 0x08001176u
#define PARAM_PATH_DELAY 0x08001119u
#define PARAM_VCPM_VOICE_CONFIG 0x08001162u
#define PARAM_VCPM_CAL_KEYS 0x0800116Bu
#define PARAM_VCPM_NUM_VOL_STEPS 0x0800116Cu
#define PARAM_VCPM_VSID 0x080011BCu
#define PARAM_VCPM_ACTIVE_CAL_KEYS 0x080011C1u
#define PARAM_VCPM_TTY_MODE 0x080011E4u
#define PARAM_VCPM_TX_DEV_PP_CH_INFO 0x08001310u
#define VCPM_CAL_KEY_VOLUME_LEVEL 0x08001166u
#define VCPM_CAL_KEY_BWE 0x08001167u
#define VCPM_CAL_KEY_VOL_BOOST 0x080011B6u
#define PROP_VCPM_TAG_INFO 0x080011B2u
#define VOICE_TAG_ENCODER 0x08001177u
#define VOICE_TAG_TX_MAILBOX 0x08001178u
#define VOICE_TAG_DECODER 0x0800117Bu
#define VOICE_TAG_RX_MAILBOX 0x0800117Cu
#define VOICE_TAG_TX_SMART_SYNC 0x080011ADu
#define CTRL_INTENT_DRIFT 0x08001089u
#define CTRL_INTENT_TIMER_DRIFT 0x080010C2u
#define CONTAINER_PP 0x0B001000u
#define CONTAINER_GC 0x0B001001u
#define MEDIA_PCM 0x09001000u
#define PERF_LOW_POWER 1u
#define PERF_LOW_LATENCY 2u
#define DIR_TX 1u
#define DIR_RX 2u
#define SCENARIO_PLAYBACK 1u
#define SCENARIO_RECORD 2u
#define SCENARIO_VOICE_CALL 3u
#define SCENARIO_DONT_CARE 0xFFFFFFFFu
#define POS_STREAM 1u
#define POS_PER_STR_PER_DEV 3u
#define POS_GLOBAL_DEV 4u
#define DOMAIN_ADSP 2u
#define STACK 8192u
#define VOICE_PP_STACK 6144u
#define VOICE_STACK 16000u
#define OUT_PORT 1u
#define IN_PORT 2u
#define MBOX_OUT_PORT 3u
#define SPLITTER_OUT_PORT_2 3u
#define TX_MBOX_IN_PORT 4u
#define TDM_DRIFT_PORT 0x80000002u
#define TDM_SS_DRIFT_PORT 0x80000003u
#define TX_DMA_DRIFT_PORT 0x80000009u
#define TX_MBOX_DRIFT_PORT 0x80000005u
#define MBOX_DRIFT_PORT 0x80000000u
#define MBOX_SS_DRIFT_PORT 0x80000004u
#define SS_MBOX_DRIFT_PORT 0xC0000001u
#define SS_TDM_DRIFT_PORT 0xC0000003u
#define LPAIF 0u
#define LPAIF_RXTX 1u
#define I2S_SECONDARY 1u
#define I2S_SD1 2u
#define WS_INTERNAL 1u
#define TDM_SECONDARY 1u
#define TDM_SYNC_SRC_INTERNAL 1u
#define TDM_CTRL_DATA_OE_ENABLE 1u
#define TDM_SYNC_NORMAL 0u
#define CODEC_TX3 4u
#define INTERLEAVED 1u
#define DEINTERLEAVED_UNPACKED 3u

typedef struct {uint8_t *p; uint32_t n, cap; int bad;} W;

static void put8(W *w, uint32_t v) {if (w->n + 1 > w->cap) {w->bad = 1; return;} w->p[w->n++] = (uint8_t)v;}
static void put16(W *w, uint32_t v) {put8(w, v); put8(w, v >> 8);}
static void put32(W *w, uint32_t v) {put16(w, v); put16(w, v >> 16);}
static void pad_to(W *w, uint32_t end) {while (!w->bad && w->n < end) put8(w, 0);}
static uint32_t align8(uint32_t v) {return (v + 7u) & ~7u;}
static uint32_t le32(const uint8_t *p) {return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;}
static void set32(W *w, uint32_t at, uint32_t v) {if (at + 4 <= w->n) {w->p[at] = (uint8_t)v; w->p[at + 1] = (uint8_t)(v >> 8); w->p[at + 2] = (uint8_t)(v >> 16); w->p[at + 3] = (uint8_t)(v >> 24);}}

/* GPR header with the packet size patched in at the end (finish). */
static void begin(W *w, uint8_t *out, uint32_t capacity, uint32_t port, uint32_t dst, uint32_t token, uint32_t opcode)
{
    w->p = out; w->n = 0; w->cap = capacity < GPR_MAX_PACKET ? capacity : GPR_MAX_PACKET; w->bad = 0;
    put32(w, 0); put32(w, GPR_DOMAIN_ADSP | GPR_DOMAIN_APPS << 8); put32(w, port); put32(w, dst); put32(w, token); put32(w, opcode);
}
static uint32_t finish(W *w)
{
    if (w->bad) return 0;
    set32(w, 0, (GPR_VERSION & 0xfu) | (GPR_HEADER_BYTES / 4) << 4 | w->n << 8);
    return w->n;
}
/* The APM command header: in-band payload of the given size follows. */
static void cmd_header(W *w, uint32_t payload) {put32(w, 0); put32(w, 0); put32(w, 0); put32(w, payload);}
static uint32_t cmd_payload_start(W *w) {uint32_t at = w->n; cmd_header(w, 0); return at;}
static void cmd_payload_end(W *w, uint32_t at) {set32(w, at + 12, w->n - at - CMD_HEADER);}
/* One parameter block: header, body written by the caller, then padding to 8 bytes; param_size counts body and padding. */
static uint32_t param_begin(W *w, uint32_t iid, uint32_t id) {uint32_t at = w->n; put32(w, iid); put32(w, id); put32(w, 0); put32(w, 0); return at;}
static void param_end(W *w, uint32_t at) {pad_to(w, at + align8(w->n - at)); set32(w, at + 8, w->n - at - PARAM_HEADER);}

typedef struct {uint32_t id, perf, direction, scenario;} Sg;
typedef struct {uint32_t id, position;} Container;
typedef struct {uint32_t module, iid, inputs, outputs;} Module;
typedef struct {uint32_t from, to;} Link;

/* One subgraph with one container (all the board topology uses). */
static uint32_t graph_open(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const Sg *sg, const Container *c,
                           const Module *m, unsigned modules, const Link *l, unsigned links)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_GRAPH_OPEN);
    const uint32_t cmd = cmd_payload_start(&w);
    uint32_t at = param_begin(&w, AR_APM_IID, PARAM_SG_CONFIG);
    put32(&w, 1);
    put32(&w, sg->id); put32(&w, 3);
    put32(&w, PROP_SG_PERF); put32(&w, 4); put32(&w, sg->perf);
    put32(&w, PROP_SG_DIRECTION); put32(&w, 4); put32(&w, sg->direction);
    put32(&w, PROP_SG_SCENARIO); put32(&w, 4); put32(&w, sg->scenario);
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_CONTAINER_CONFIG);
    put32(&w, 1);
    put32(&w, c->id); put32(&w, 4);
    put32(&w, PROP_CONT_CAPS); put32(&w, 8); put32(&w, 1); put32(&w, CONTAINER_GC);
    put32(&w, PROP_CONT_POS); put32(&w, 4); put32(&w, c->position);
    put32(&w, PROP_CONT_STACK); put32(&w, 4); put32(&w, STACK);
    put32(&w, PROP_CONT_DOMAIN); put32(&w, 4); put32(&w, DOMAIN_ADSP);
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_LIST);
    put32(&w, 1);
    put32(&w, sg->id); put32(&w, c->id); put32(&w, modules);
    for (unsigned i = 0; i < modules; ++i) {put32(&w, m[i].module); put32(&w, m[i].iid);}
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_PROP);
    put32(&w, modules);
    for (unsigned i = 0; i < modules; ++i) {
        put32(&w, m[i].iid); put32(&w, 1); put32(&w, PROP_PORT_INFO); put32(&w, 8); put32(&w, m[i].inputs); put32(&w, m[i].outputs);
    }
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_CONN);
    put32(&w, links);
    for (unsigned i = 0; i < links; ++i) {put32(&w, l[i].from); put32(&w, OUT_PORT); put32(&w, l[i].to); put32(&w, IN_PORT);}
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_open_speaker_device(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token)
{
    static const Sg sg = {AR_SG_SPEAKER, PERF_LOW_LATENCY, DIR_TX, SCENARIO_PLAYBACK};
    static const Container c = {AR_SG_SPEAKER, POS_STREAM};
    static const Module m[] = {{AR_MOD_I2S_SINK, AR_IID_SPEAKER_I2S, 1, 0}};
    return graph_open(out, capacity, port, token, &sg, &c, m, 1, 0, 0);
}

uint32_t ar_open_playback_stream(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token)
{
    static const Sg sg = {AR_SG_PLAY, PERF_LOW_LATENCY, DIR_RX, SCENARIO_PLAYBACK};
    static const Container c = {AR_SG_PLAY, POS_STREAM};
    static const Module m[] = {{AR_MOD_WR_SHMEM, AR_IID_PLAY_SHMEM, 0, 1}, {AR_MOD_PCM_DEC, AR_IID_PLAY_DEC, 1, 1},
                               {AR_MOD_PCM_CNV, AR_IID_PLAY_CNV, 1, 1}};
    static const Link l[] = {{AR_IID_PLAY_SHMEM, AR_IID_PLAY_DEC}, {AR_IID_PLAY_DEC, AR_IID_PLAY_CNV}, {AR_IID_PLAY_CNV, AR_IID_SPEAKER_I2S}};
    return graph_open(out, capacity, port, token, &sg, &c, m, 3, l, 3);
}

uint32_t ar_open_mic_device(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token)
{
    static const Sg sg = {AR_SG_MIC, PERF_LOW_LATENCY, DIR_TX, SCENARIO_RECORD};
    static const Container c = {AR_SG_MIC, POS_GLOBAL_DEV};
    static const Module m[] = {{AR_MOD_CODEC_DMA_SOURCE, AR_IID_MIC_DMA, 0, 1}};
    return graph_open(out, capacity, port, token, &sg, &c, m, 1, 0, 0);
}

uint32_t ar_open_capture_stream(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token)
{
    static const Sg sg = {AR_SG_CAPTURE, PERF_LOW_LATENCY, DIR_TX, SCENARIO_RECORD};
    static const Container c = {AR_SG_CAPTURE, POS_GLOBAL_DEV};
    static const Module m[] = {{AR_MOD_PCM_CNV, AR_IID_CAP_CNV, 1, 1}, {AR_MOD_PCM_ENC, AR_IID_CAP_ENC, 1, 1},
                               {AR_MOD_RD_SHMEM, AR_IID_CAP_SHMEM, 1, 0}};
    static const Link l[] = {{AR_IID_MIC_DMA, AR_IID_CAP_CNV}, {AR_IID_CAP_CNV, AR_IID_CAP_ENC}, {AR_IID_CAP_ENC, AR_IID_CAP_SHMEM}};
    return graph_open(out, capacity, port, token, &sg, &c, m, 3, l, 3);
}

static void hw_ep_mf(W *w, uint32_t iid, const ArFormat *f)
{
    const uint32_t at = param_begin(w, iid, PARAM_HW_EP_MF);
    put32(w, f->rate); put16(w, f->bits); put16(w, f->channels); put32(w, 1);
    param_end(w, at);
}
static void frame_size_factor(W *w, uint32_t iid)
{
    const uint32_t at = param_begin(w, iid, PARAM_FRAME_SIZE_FACTOR);
    put32(w, 1);
    param_end(w, at);
}
static void channel_map(W *w, unsigned channels) {for (unsigned i = 0; i < channels; ++i) put8(w, i + 1);}   /* FL = 1, FR = 2 */

uint32_t ar_config_speaker_device_sd(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const ArFormat *f, uint16_t sd_line)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, AR_IID_SPEAKER_I2S, PARAM_I2S_INTF);
    put32(&w, LPAIF); put32(&w, I2S_SECONDARY); put16(&w, sd_line); put16(&w, WS_INTERNAL);
    param_end(&w, at);
    hw_ep_mf(&w, AR_IID_SPEAKER_I2S, f);
    frame_size_factor(&w, AR_IID_SPEAKER_I2S);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_config_speaker_device(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const ArFormat *f)
{
    return ar_config_speaker_device_sd(out, capacity, port, token, f, I2S_SD1);
}

uint32_t ar_open_speaker_tdm(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token)
{
    static const Sg sg = {AR_SG_SPEAKER, PERF_LOW_LATENCY, DIR_TX, SCENARIO_PLAYBACK};
    static const Container c = {AR_SG_SPEAKER, POS_STREAM};
    static const Module m[] = {{AR_MOD_TDM_SINK, AR_IID_SPEAKER_I2S, 1, 0}};
    return graph_open(out, capacity, port, token, &sg, &c, m, 1, 0, 0);
}

uint32_t ar_config_speaker_tdm(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const ArFormat *f,
                               uint16_t lane_mask, uint16_t sync_mode, uint16_t data_delay)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    uint32_t at = param_begin(&w, AR_IID_SPEAKER_I2S, PARAM_TDM_INTF);
    put32(&w, LPAIF); put32(&w, TDM_SECONDARY);
    put16(&w, TDM_SYNC_SRC_INTERNAL); put16(&w, TDM_CTRL_DATA_OE_ENABLE);
    put32(&w, 0x3u); put16(&w, 4u); put16(&w, f->bits);
    put16(&w, sync_mode); put16(&w, TDM_SYNC_NORMAL); put16(&w, data_delay); put16(&w, 0u);
    param_end(&w, at);
    at = param_begin(&w, AR_IID_SPEAKER_I2S, PARAM_TDM_LANE);
    put16(&w, lane_mask); put16(&w, 0u);
    param_end(&w, at);
    hw_ep_mf(&w, AR_IID_SPEAKER_I2S, f);
    frame_size_factor(&w, AR_IID_SPEAKER_I2S);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_config_mic_device(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const ArFormat *f, uint32_t channel_mask)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    hw_ep_mf(&w, AR_IID_MIC_DMA, f);
    frame_size_factor(&w, AR_IID_MIC_DMA);
    uint32_t at = param_begin(&w, AR_IID_MIC_DMA, PARAM_CODEC_DMA_INTF);
    put32(&w, LPAIF_RXTX); put32(&w, CODEC_TX3); put32(&w, channel_mask);
    param_end(&w, at);
    at = param_begin(&w, AR_IID_MIC_DMA, PARAM_HW_EP_POWER_MODE);
    put32(&w, 0);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

/* PCM output format of a decoder, converter or encoder. */
static void pcm_output(W *w, uint32_t iid, const ArFormat *f, uint32_t interleaving)
{
    const uint32_t at = param_begin(w, iid, PARAM_PCM_OUTPUT);
    put32(w, 1); put32(w, MEDIA_PCM); put32(w, (16u + f->channels + 3u) & ~3u);
    put16(w, f->bits); put16(w, 1); put16(w, f->bits); put16(w, f->bits - 1u); put16(w, 1); put16(w, interleaving); put16(w, 0);
    put16(w, f->channels);
    channel_map(w, f->channels);
    param_end(w, at);
}

uint32_t ar_config_playback_stream(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const ArFormat *f)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    pcm_output(&w, AR_IID_PLAY_DEC, f, INTERLEAVED);
    pcm_output(&w, AR_IID_PLAY_CNV, f, DEINTERLEAVED_UNPACKED);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_config_capture_stream(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const ArFormat *f)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    pcm_output(&w, AR_IID_CAP_CNV, f, INTERLEAVED);
    pcm_output(&w, AR_IID_CAP_ENC, f, INTERLEAVED);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

/* The input media format of the playback shared memory endpoint, sent to the endpoint itself. */
uint32_t ar_config_playback_shmem(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const ArFormat *f)
{
    W w;
    begin(&w, out, capacity, port, AR_IID_PLAY_SHMEM, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, AR_IID_PLAY_SHMEM, PARAM_MEDIA_FORMAT);
    const uint32_t body = align8(12u + 16u + f->channels);
    put32(&w, 1); put32(&w, MEDIA_PCM); put32(&w, body + PARAM_HEADER - 12u);
    put32(&w, f->rate); put16(&w, f->bits); put16(&w, 1); put16(&w, f->bits); put16(&w, f->bits - 1u); put16(&w, 1);
    put16(&w, f->channels);
    channel_map(&w, f->channels);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_graph_command_list(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t opcode, const uint32_t *sgs, uint32_t count)
{
    if (!sgs || !count) return 0;
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, opcode);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, AR_APM_IID, PARAM_SG_LIST);
    put32(&w, count);
    for (uint32_t i = 0; i < count; ++i) put32(&w, sgs[i]);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_graph_command(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t opcode, uint32_t sg)
{
    return ar_graph_command_list(out, capacity, port, token, opcode, &sg, 1u);
}

uint32_t ar_open_voice_rx_dev(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_GRAPH_OPEN);
    const uint32_t cmd = cmd_payload_start(&w);
    uint32_t at = param_begin(&w, AR_APM_IID, PARAM_SG_CONFIG);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_RX_DEV); put32(&w, 3u);
    put32(&w, PROP_SG_PERF);      put32(&w, 4u); put32(&w, PERF_LOW_LATENCY);
    put32(&w, PROP_SG_DIRECTION); put32(&w, 4u); put32(&w, DIR_RX);
    put32(&w, PROP_SG_SCENARIO);  put32(&w, 4u); put32(&w, SCENARIO_DONT_CARE);
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_CONTAINER_CONFIG);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_RX_DEV); put32(&w, 7u);
    put32(&w, PROP_CONT_CAPS);         put32(&w, 8u); put32(&w, 1u); put32(&w, CONTAINER_GC);
    put32(&w, PROP_CONT_POS);          put32(&w, 4u); put32(&w, POS_GLOBAL_DEV);
    put32(&w, PROP_CONT_STACK);        put32(&w, 4u); put32(&w, 4096u);
    put32(&w, PROP_CONT_DOMAIN);       put32(&w, 4u); put32(&w, DOMAIN_ADSP);
    put32(&w, PROP_CONT_PARENT_ID);    put32(&w, 4u); put32(&w, 0xFFFFFFFFu);
    put32(&w, PROP_CONT_HEAP_ID);      put32(&w, 4u); put32(&w, 1u);
    put32(&w, PROP_CONT_PEER_HEAP_ID); put32(&w, 4u); put32(&w, 1u);
    param_end(&w, at);
    static const Module mods[] = {
        {AR_MOD_TRM,      AR_IID_VOICE_TRM, 1u, 1u},
        {AR_MOD_TDM_SINK, AR_IID_VOICE_TDM, 1u, 0u},
    };
    const unsigned nmods = 2u;
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_LIST);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_RX_DEV); put32(&w, AR_SG_VOICE_RX_DEV); put32(&w, nmods);
    for (unsigned i = 0; i < nmods; ++i) {put32(&w, mods[i].module); put32(&w, mods[i].iid);}
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_PROP);
    put32(&w, nmods);
    for (unsigned i = 0; i < nmods; ++i) {
        put32(&w, mods[i].iid); put32(&w, 1u); put32(&w, PROP_PORT_INFO); put32(&w, 8u);
        put32(&w, mods[i].inputs); put32(&w, mods[i].outputs);
    }
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_CONN);
    put32(&w, 1u);
    put32(&w, AR_IID_VOICE_TRM); put32(&w, OUT_PORT); put32(&w, AR_IID_VOICE_TDM); put32(&w, IN_PORT);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

static uint32_t config_tdm_sink(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token,
                                uint32_t sink_iid, const ArFormat *f,
                                uint16_t lane_mask, uint16_t sync_mode, uint16_t data_delay)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    uint32_t at = param_begin(&w, sink_iid, PARAM_TDM_INTF);
    put32(&w, LPAIF); put32(&w, TDM_SECONDARY);
    put16(&w, TDM_SYNC_SRC_INTERNAL); put16(&w, TDM_CTRL_DATA_OE_ENABLE);
    put32(&w, 0x3u); put16(&w, 4u); put16(&w, f->bits);
    put16(&w, sync_mode); put16(&w, TDM_SYNC_NORMAL); put16(&w, data_delay); put16(&w, 0u);
    param_end(&w, at);
    at = param_begin(&w, sink_iid, PARAM_TDM_LANE);
    put16(&w, lane_mask); put16(&w, 0u);
    param_end(&w, at);
    hw_ep_mf(&w, sink_iid, f);
    frame_size_factor(&w, sink_iid);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_config_voice_rx_dev(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token,
                                const ArFormat *f, uint16_t lane_mask, uint16_t sync_mode, uint16_t data_delay)
{
    return config_tdm_sink(out, capacity, port, token, AR_IID_VOICE_TDM, f, lane_mask, sync_mode, data_delay);
}

uint32_t ar_build_voice_rx_stream_payload(uint8_t *payload, uint32_t capacity, uint32_t vsid)
{
    (void)vsid;
    if (!payload || !capacity) return 0;
    static const Module strm_mods[] = {
        {AR_MOD_VOICE_RX_MBOX, AR_IID_VOICE_RX_MBOX,  0u, 1u},
        {AR_MOD_VOC_DEC,       AR_IID_VOICE_DEC,      1u, 1u},
    };
    static const Module pp_mods[] = {
        {AR_MOD_MFC,           AR_IID_VOICE_MFC,      1u, 1u},
        {AR_MOD_SAMPLE_SLIP,   AR_IID_VOICE_SS,       1u, 1u},
        {AR_MOD_GAIN,          AR_IID_VOICE_GAIN,     1u, 1u},
        {AR_MOD_SPLITTER,      AR_IID_VOICE_SPLITTER, 1u, 2u},
    };
    const unsigned nstrm = 2u;
    const unsigned npp = 4u;
    W w = {payload, 0u, capacity, 0};

    uint32_t at = param_begin(&w, AR_APM_IID, PARAM_SG_CONFIG);
    put32(&w, 2u);
    put32(&w, AR_SG_VOICE_RX_STRM); put32(&w, 4u);
    put32(&w, PROP_SG_PERF);      put32(&w, 4u); put32(&w, PERF_LOW_POWER);
    put32(&w, PROP_SG_DIRECTION); put32(&w, 4u); put32(&w, DIR_RX);
    put32(&w, PROP_SG_SCENARIO);  put32(&w, 4u); put32(&w, SCENARIO_VOICE_CALL);
    put32(&w, PROP_SG_VSID);      put32(&w, 4u); put32(&w, VSID_DONT_CARE);
    put32(&w, AR_SG_VOICE_RX_PP); put32(&w, 4u);
    put32(&w, PROP_SG_PERF);      put32(&w, 4u); put32(&w, PERF_LOW_POWER);
    put32(&w, PROP_SG_DIRECTION); put32(&w, 4u); put32(&w, DIR_RX);
    put32(&w, PROP_SG_SCENARIO);  put32(&w, 4u); put32(&w, SCENARIO_VOICE_CALL);
    put32(&w, PROP_SG_VSID);      put32(&w, 4u); put32(&w, VSID_DONT_CARE);
    param_end(&w, at);

    at = param_begin(&w, AR_APM_IID, PARAM_CONTAINER_CONFIG);
    put32(&w, 2u);
    put32(&w, AR_SG_VOICE_RX_STRM); put32(&w, 7u);
    put32(&w, PROP_CONT_CAPS);         put32(&w, 8u); put32(&w, 1u); put32(&w, CONTAINER_GC);
    put32(&w, PROP_CONT_POS);          put32(&w, 4u); put32(&w, POS_STREAM);
    put32(&w, PROP_CONT_STACK);        put32(&w, 4u); put32(&w, VOICE_STACK);
    put32(&w, PROP_CONT_DOMAIN);       put32(&w, 4u); put32(&w, DOMAIN_ADSP);
    put32(&w, PROP_CONT_PARENT_ID);    put32(&w, 4u); put32(&w, 0xFFFFFFFFu);
    put32(&w, PROP_CONT_HEAP_ID);      put32(&w, 4u); put32(&w, 1u);
    put32(&w, PROP_CONT_PEER_HEAP_ID); put32(&w, 4u); put32(&w, 1u);
    put32(&w, AR_SG_VOICE_RX_PP); put32(&w, 7u);
    put32(&w, PROP_CONT_CAPS);         put32(&w, 8u); put32(&w, 1u); put32(&w, CONTAINER_PP);
    put32(&w, PROP_CONT_POS);          put32(&w, 4u); put32(&w, POS_PER_STR_PER_DEV);
    put32(&w, PROP_CONT_STACK);        put32(&w, 4u); put32(&w, VOICE_PP_STACK);
    put32(&w, PROP_CONT_DOMAIN);       put32(&w, 4u); put32(&w, DOMAIN_ADSP);
    put32(&w, PROP_CONT_PARENT_ID);    put32(&w, 4u); put32(&w, 0xFFFFFFFFu);
    put32(&w, PROP_CONT_HEAP_ID);      put32(&w, 4u); put32(&w, 1u);
    put32(&w, PROP_CONT_PEER_HEAP_ID); put32(&w, 4u); put32(&w, 1u);
    param_end(&w, at);

    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_LIST);
    put32(&w, 2u);
    put32(&w, AR_SG_VOICE_RX_STRM); put32(&w, AR_SG_VOICE_RX_STRM); put32(&w, nstrm);
    for (unsigned i = 0; i < nstrm; ++i) {put32(&w, strm_mods[i].module); put32(&w, strm_mods[i].iid);}
    put32(&w, AR_SG_VOICE_RX_PP); put32(&w, AR_SG_VOICE_RX_PP); put32(&w, npp);
    for (unsigned i = 0; i < npp; ++i) {put32(&w, pp_mods[i].module); put32(&w, pp_mods[i].iid);}
    param_end(&w, at);

    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_PROP);
    put32(&w, nstrm + npp);
    for (unsigned i = 0; i < nstrm; ++i) {
        put32(&w, strm_mods[i].iid); put32(&w, 1u); put32(&w, PROP_PORT_INFO); put32(&w, 8u);
        put32(&w, strm_mods[i].inputs); put32(&w, strm_mods[i].outputs);
    }
    for (unsigned i = 0; i < npp; ++i) {
        put32(&w, pp_mods[i].iid); put32(&w, 1u); put32(&w, PROP_PORT_INFO); put32(&w, 8u);
        put32(&w, pp_mods[i].inputs); put32(&w, pp_mods[i].outputs);
    }
    param_end(&w, at);

    /* K80 ACDB order: RX_MBOX:3 -> VOC_DEC:2 -> MFC:2 -> SAMPLE_SLIP:2 -> GAIN:2 -> SPLITTER:2 -> TRM:2 */
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_CONN);
    put32(&w, 6u);
    put32(&w, AR_IID_VOICE_RX_MBOX);  put32(&w, MBOX_OUT_PORT); put32(&w, AR_IID_VOICE_DEC);      put32(&w, IN_PORT);
    put32(&w, AR_IID_VOICE_DEC);      put32(&w, OUT_PORT);      put32(&w, AR_IID_VOICE_MFC);      put32(&w, IN_PORT);
    put32(&w, AR_IID_VOICE_MFC);      put32(&w, OUT_PORT);      put32(&w, AR_IID_VOICE_SS);       put32(&w, IN_PORT);
    put32(&w, AR_IID_VOICE_SS);       put32(&w, OUT_PORT);      put32(&w, AR_IID_VOICE_GAIN);     put32(&w, IN_PORT);
    put32(&w, AR_IID_VOICE_GAIN);     put32(&w, OUT_PORT);      put32(&w, AR_IID_VOICE_SPLITTER); put32(&w, IN_PORT);
    put32(&w, AR_IID_VOICE_SPLITTER); put32(&w, OUT_PORT);      put32(&w, AR_IID_VOICE_TRM);      put32(&w, IN_PORT);
    param_end(&w, at);

    at = param_begin(&w, AR_APM_IID, PARAM_CTRL_LINK_CFG);
    put32(&w, 3u);
    /* 1. TDM_SINK <-> RX_MBOX module instance info (K80 ACDB @0xb7b46) */
    put32(&w, AR_IID_VOICE_TDM);     put32(&w, TDM_DRIFT_PORT);
    put32(&w, AR_IID_VOICE_RX_MBOX); put32(&w, MBOX_DRIFT_PORT);
    put32(&w, 2u);
    put32(&w, PARAM_CTRL_LINK_INTENT); put32(&w, 8u); put32(&w, 1u); put32(&w, CTRL_INTENT_DRIFT);
    put32(&w, PARAM_CTRL_LINK_HEAP);   put32(&w, 4u); put32(&w, 1u);
    /* 2. RX_MBOX <-> SAMPLE_SLIP timer drift info (K80 ACDB @0xb7ace) */
    put32(&w, AR_IID_VOICE_RX_MBOX); put32(&w, MBOX_SS_DRIFT_PORT);
    put32(&w, AR_IID_VOICE_SS);      put32(&w, SS_MBOX_DRIFT_PORT);
    put32(&w, 2u);
    put32(&w, PARAM_CTRL_LINK_INTENT); put32(&w, 8u); put32(&w, 1u); put32(&w, CTRL_INTENT_TIMER_DRIFT);
    put32(&w, PARAM_CTRL_LINK_HEAP);   put32(&w, 4u); put32(&w, 1u);
    /* 3. TDM_SINK <-> SAMPLE_SLIP timer drift info (K80 ACDB @0xb7b82) */
    put32(&w, AR_IID_VOICE_TDM);     put32(&w, TDM_SS_DRIFT_PORT);
    put32(&w, AR_IID_VOICE_SS);      put32(&w, SS_TDM_DRIFT_PORT);
    put32(&w, 2u);
    put32(&w, PARAM_CTRL_LINK_INTENT); put32(&w, 8u); put32(&w, 1u); put32(&w, CTRL_INTENT_TIMER_DRIFT);
    put32(&w, PARAM_CTRL_LINK_HEAP);   put32(&w, 4u); put32(&w, 1u);
    param_end(&w, at);

    at = param_begin(&w, AR_VCPM_IID, PARAM_VCPM_VOICE_CONFIG);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_RX_STRM); put32(&w, 1u);
    put32(&w, PROP_VCPM_TAG_INFO);  put32(&w, 20u);
    put32(&w, 2u);
    put32(&w, VOICE_TAG_DECODER);    put32(&w, AR_IID_VOICE_DEC);
    put32(&w, VOICE_TAG_RX_MAILBOX); put32(&w, AR_IID_VOICE_RX_MBOX);
    param_end(&w, at);

    return w.bad ? 0u : w.n;
}

/* Out-of-band GRAPH_OPEN: exact apm_cmd_header_t word order
 * { payload_address_lsw, payload_address_msw, mem_map_handle, payload_size }. */
uint32_t ar_open_oob(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token,
                     uint64_t dsp_address, uint32_t mem_handle, uint32_t payload_bytes)
{
    if (!mem_handle || !payload_bytes || (dsp_address & 31u)) return 0;
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_GRAPH_OPEN);
    put32(&w, (uint32_t)dsp_address);
    put32(&w, (uint32_t)(dsp_address >> 32));
    put32(&w, mem_handle);
    put32(&w, payload_bytes);
    return finish(&w);
}

uint32_t ar_config_voice_rx_stream(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token,
                                   const ArFormat *f, uint16_t gain_q13)
{
    if (!f || f->channels < 1u || f->channels > 2u) return 0;
    if (gain_q13 > AR_GAIN_Q13_30PCT) gain_q13 = AR_GAIN_Q13_30PCT;
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    uint32_t at = param_begin(&w, AR_IID_VOICE_MFC, PARAM_MFC_OUTPUT_MEDIA_FMT);
    put32(&w, f->rate);
    put16(&w, f->bits);
    put16(&w, f->channels);
    for (unsigned i = 0; i < f->channels; ++i) put16(&w, (uint16_t)(i + 1u));
    param_end(&w, at);
    at = param_begin(&w, AR_IID_VOICE_GAIN, PARAM_GAIN);
    put16(&w, gain_q13);
    put16(&w, 0u);
    param_end(&w, at);
    at = param_begin(&w, AR_IID_VOICE_GAIN, AR_PARAM_MODULE_ENABLE);
    put32(&w, 1u);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_config_voice_vcpm(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t vsid)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    uint32_t at = param_begin(&w, AR_VCPM_IID, PARAM_VCPM_VSID);
    put32(&w, vsid);
    param_end(&w, at);
    at = param_begin(&w, AR_VCPM_IID, PARAM_VCPM_TX_DEV_PP_CH_INFO);
    put32(&w, vsid);
    put32(&w, 1u);
    param_end(&w, at);
    at = param_begin(&w, AR_VCPM_IID, PARAM_VCPM_NUM_VOL_STEPS);
    put32(&w, vsid);
    put32(&w, 6u);
    param_end(&w, at);
    at = param_begin(&w, AR_VCPM_IID, PARAM_VCPM_CAL_KEYS);
    put32(&w, vsid);
    put32(&w, 3u);
    put32(&w, VCPM_CAL_KEY_VOLUME_LEVEL); put32(&w, 0u);
    put32(&w, VCPM_CAL_KEY_VOL_BOOST);    put32(&w, 0u);
    put32(&w, VCPM_CAL_KEY_BWE);          put32(&w, 0u);
    param_end(&w, at);
    at = param_begin(&w, AR_VCPM_IID, PARAM_VCPM_TTY_MODE);
    put32(&w, vsid);
    put32(&w, 0u);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_register_module_event(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token,
                                  uint32_t module_iid, uint32_t event_id, uint32_t is_register)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_REGISTER_MODULE_EVENTS);
    const uint32_t cmd = cmd_payload_start(&w);
    put32(&w, module_iid);
    put32(&w, event_id);
    put32(&w, is_register ? 1u : 0u);
    put32(&w, 0u);
    put32(&w, 0u);
    put32(&w, 0u);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_get_vcpm_active_cal_keys(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t sg_id, uint32_t max_pairs)
{
    if (max_pairs < 1u) max_pairs = 1u;
    if (max_pairs > 4u) max_pairs = 4u;
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_GET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, AR_VCPM_IID, PARAM_VCPM_ACTIVE_CAL_KEYS);
    put32(&w, sg_id);
    put32(&w, max_pairs);
    put32(&w, 0u);
    for (uint32_t i = 0; i < max_pairs; ++i) {put32(&w, 0u); put32(&w, 0u);}
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_get_path_delay(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t src_iid, uint32_t dst_iid)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_GET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, AR_APM_IID, PARAM_PATH_DELAY);
    put32(&w, 1u);
    put32(&w, src_iid);
    put32(&w, 0u);
    put32(&w, dst_iid);
    put32(&w, 0u);
    put32(&w, 0u);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_set_u32_param(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t iid, uint32_t pid, uint32_t val)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, iid, pid);
    put32(&w, val);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_get_u32_param(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t iid, uint32_t pid, uint32_t body_words)
{
    if (body_words < 1u) body_words = 1u;
    if (body_words > 4u) body_words = 4u;
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_GET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, iid, pid);
    for (uint32_t i = 0; i < body_words; ++i) put32(&w, 0u);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_open_voice_tx_dev(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_GRAPH_OPEN);
    const uint32_t cmd = cmd_payload_start(&w);
    uint32_t at = param_begin(&w, AR_APM_IID, PARAM_SG_CONFIG);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_TX_DEV); put32(&w, 3u);
    put32(&w, PROP_SG_PERF);      put32(&w, 4u); put32(&w, PERF_LOW_LATENCY);
    put32(&w, PROP_SG_DIRECTION); put32(&w, 4u); put32(&w, DIR_TX);
    put32(&w, PROP_SG_SCENARIO);  put32(&w, 4u); put32(&w, SCENARIO_DONT_CARE);
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_CONTAINER_CONFIG);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_TX_DEV); put32(&w, 7u);
    put32(&w, PROP_CONT_CAPS);         put32(&w, 8u); put32(&w, 1u); put32(&w, CONTAINER_GC);
    put32(&w, PROP_CONT_POS);          put32(&w, 4u); put32(&w, POS_GLOBAL_DEV);
    put32(&w, PROP_CONT_STACK);        put32(&w, 4u); put32(&w, STACK);
    put32(&w, PROP_CONT_DOMAIN);       put32(&w, 4u); put32(&w, DOMAIN_ADSP);
    put32(&w, PROP_CONT_PARENT_ID);    put32(&w, 4u); put32(&w, 0xFFFFFFFFu);
    put32(&w, PROP_CONT_HEAP_ID);      put32(&w, 4u); put32(&w, 1u);
    put32(&w, PROP_CONT_PEER_HEAP_ID); put32(&w, 4u); put32(&w, 1u);
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_LIST);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_TX_DEV); put32(&w, AR_SG_VOICE_TX_DEV); put32(&w, 1u);
    put32(&w, AR_MOD_CODEC_DMA_SOURCE); put32(&w, AR_IID_MIC_DMA);
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_PROP);
    put32(&w, 1u);
    put32(&w, AR_IID_MIC_DMA); put32(&w, 1u); put32(&w, PROP_PORT_INFO); put32(&w, 8u);
    put32(&w, 0u); put32(&w, 1u);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_build_voice_tx_stream_payload(uint8_t *payload, uint32_t capacity, uint32_t vsid)
{
    (void)vsid;
    if (!payload || !capacity) return 0;
    static const Module pp_mods[] = {
        {AR_MOD_MFC,        AR_IID_VOICE_TX_MFC,     1u, 1u},
        {AR_MOD_SMART_SYNC, AR_IID_VOICE_SMART_SYNC, 1u, 1u},
    };
    static const Module strm_mods[] = {
        {AR_MOD_VOC_ENC,       AR_IID_VOICE_ENC,     1u, 1u},
        {AR_MOD_VOICE_TX_MBOX, AR_IID_VOICE_TX_MBOX, 1u, 0u},
    };
    const unsigned npp = 2u;
    const unsigned nstrm = 2u;
    W w = {payload, 0u, capacity, 0};

    uint32_t at = param_begin(&w, AR_APM_IID, PARAM_SG_CONFIG);
    put32(&w, 2u);
    put32(&w, AR_SG_VOICE_TX_PP); put32(&w, 4u);
    put32(&w, PROP_SG_PERF);      put32(&w, 4u); put32(&w, PERF_LOW_POWER);
    put32(&w, PROP_SG_DIRECTION); put32(&w, 4u); put32(&w, DIR_TX);
    put32(&w, PROP_SG_SCENARIO);  put32(&w, 4u); put32(&w, SCENARIO_VOICE_CALL);
    put32(&w, PROP_SG_VSID);      put32(&w, 4u); put32(&w, VSID_DONT_CARE);
    put32(&w, AR_SG_VOICE_TX_STRM); put32(&w, 4u);
    put32(&w, PROP_SG_PERF);      put32(&w, 4u); put32(&w, PERF_LOW_POWER);
    put32(&w, PROP_SG_DIRECTION); put32(&w, 4u); put32(&w, DIR_TX);
    put32(&w, PROP_SG_SCENARIO);  put32(&w, 4u); put32(&w, SCENARIO_VOICE_CALL);
    put32(&w, PROP_SG_VSID);      put32(&w, 4u); put32(&w, VSID_DONT_CARE);
    param_end(&w, at);

    at = param_begin(&w, AR_APM_IID, PARAM_CONTAINER_CONFIG);
    put32(&w, 2u);
    put32(&w, AR_SG_VOICE_TX_PP); put32(&w, 7u);
    put32(&w, PROP_CONT_CAPS);         put32(&w, 8u); put32(&w, 1u); put32(&w, CONTAINER_PP);
    put32(&w, PROP_CONT_POS);          put32(&w, 4u); put32(&w, POS_PER_STR_PER_DEV);
    put32(&w, PROP_CONT_STACK);        put32(&w, 4u); put32(&w, 4096u);
    put32(&w, PROP_CONT_DOMAIN);       put32(&w, 4u); put32(&w, DOMAIN_ADSP);
    put32(&w, PROP_CONT_PARENT_ID);    put32(&w, 4u); put32(&w, 0xFFFFFFFFu);
    put32(&w, PROP_CONT_HEAP_ID);      put32(&w, 4u); put32(&w, 1u);
    put32(&w, PROP_CONT_PEER_HEAP_ID); put32(&w, 4u); put32(&w, 1u);
    put32(&w, AR_SG_VOICE_TX_STRM); put32(&w, 7u);
    put32(&w, PROP_CONT_CAPS);         put32(&w, 8u); put32(&w, 1u); put32(&w, CONTAINER_GC);
    put32(&w, PROP_CONT_POS);          put32(&w, 4u); put32(&w, POS_STREAM);
    put32(&w, PROP_CONT_STACK);        put32(&w, 4u); put32(&w, VOICE_STACK);
    put32(&w, PROP_CONT_DOMAIN);       put32(&w, 4u); put32(&w, DOMAIN_ADSP);
    put32(&w, PROP_CONT_PARENT_ID);    put32(&w, 4u); put32(&w, 0xFFFFFFFFu);
    put32(&w, PROP_CONT_HEAP_ID);      put32(&w, 4u); put32(&w, 1u);
    put32(&w, PROP_CONT_PEER_HEAP_ID); put32(&w, 4u); put32(&w, 1u);
    param_end(&w, at);

    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_LIST);
    put32(&w, 2u);
    put32(&w, AR_SG_VOICE_TX_PP); put32(&w, AR_SG_VOICE_TX_PP); put32(&w, npp);
    for (unsigned i = 0; i < npp; ++i) {put32(&w, pp_mods[i].module); put32(&w, pp_mods[i].iid);}
    put32(&w, AR_SG_VOICE_TX_STRM); put32(&w, AR_SG_VOICE_TX_STRM); put32(&w, nstrm);
    for (unsigned i = 0; i < nstrm; ++i) {put32(&w, strm_mods[i].module); put32(&w, strm_mods[i].iid);}
    param_end(&w, at);

    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_PROP);
    put32(&w, npp + nstrm);
    for (unsigned i = 0; i < npp; ++i) {
        put32(&w, pp_mods[i].iid); put32(&w, 1u); put32(&w, PROP_PORT_INFO); put32(&w, 8u);
        put32(&w, pp_mods[i].inputs); put32(&w, pp_mods[i].outputs);
    }
    for (unsigned i = 0; i < nstrm; ++i) {
        put32(&w, strm_mods[i].iid); put32(&w, 1u); put32(&w, PROP_PORT_INFO); put32(&w, 8u);
        put32(&w, strm_mods[i].inputs); put32(&w, strm_mods[i].outputs);
    }
    param_end(&w, at);

    /* K80 ACDB: MIC_DMA:1 -> TX_MFC:2 -> SMART_SYNC:2 -> VOC_ENC:2 -> TX_MBOX:4 */
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_CONN);
    put32(&w, 4u);
    put32(&w, AR_IID_MIC_DMA);          put32(&w, OUT_PORT); put32(&w, AR_IID_VOICE_TX_MFC);     put32(&w, IN_PORT);
    put32(&w, AR_IID_VOICE_TX_MFC);     put32(&w, OUT_PORT); put32(&w, AR_IID_VOICE_SMART_SYNC); put32(&w, IN_PORT);
    put32(&w, AR_IID_VOICE_SMART_SYNC); put32(&w, OUT_PORT); put32(&w, AR_IID_VOICE_ENC);        put32(&w, IN_PORT);
    put32(&w, AR_IID_VOICE_ENC);        put32(&w, OUT_PORT); put32(&w, AR_IID_VOICE_TX_MBOX);    put32(&w, TX_MBOX_IN_PORT);
    param_end(&w, at);

    /* K80 ACDB @0xb70c6: CODEC_DMA_SOURCE:0x80000009 <-> TX_MBOX:0x80000005 (0x08001089) */
    at = param_begin(&w, AR_APM_IID, PARAM_CTRL_LINK_CFG);
    put32(&w, 1u);
    put32(&w, AR_IID_MIC_DMA);       put32(&w, TX_DMA_DRIFT_PORT);
    put32(&w, AR_IID_VOICE_TX_MBOX); put32(&w, TX_MBOX_DRIFT_PORT);
    put32(&w, 2u);
    put32(&w, PARAM_CTRL_LINK_INTENT); put32(&w, 8u); put32(&w, 1u); put32(&w, CTRL_INTENT_DRIFT);
    put32(&w, PARAM_CTRL_LINK_HEAP);   put32(&w, 4u); put32(&w, 1u);
    param_end(&w, at);

    at = param_begin(&w, AR_VCPM_IID, PARAM_VCPM_VOICE_CONFIG);
    put32(&w, 2u);
    put32(&w, AR_SG_VOICE_TX_PP);   put32(&w, 1u);
    put32(&w, PROP_VCPM_TAG_INFO);  put32(&w, 12u);
    put32(&w, 1u);
    put32(&w, VOICE_TAG_TX_SMART_SYNC); put32(&w, AR_IID_VOICE_SMART_SYNC);
    put32(&w, AR_SG_VOICE_TX_STRM); put32(&w, 1u);
    put32(&w, PROP_VCPM_TAG_INFO);  put32(&w, 20u);
    put32(&w, 2u);
    put32(&w, VOICE_TAG_ENCODER);    put32(&w, AR_IID_VOICE_ENC);
    put32(&w, VOICE_TAG_TX_MAILBOX); put32(&w, AR_IID_VOICE_TX_MBOX);
    param_end(&w, at);

    return w.bad ? 0u : w.n;
}

uint32_t ar_config_voice_tx_stream(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const ArFormat *f)
{
    if (!f || f->channels < 1u || f->channels > 2u) return 0;
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, AR_IID_VOICE_TX_MFC, PARAM_MFC_OUTPUT_MEDIA_FMT);
    put32(&w, f->rate);
    put16(&w, f->bits);
    put16(&w, f->channels);
    for (unsigned i = 0; i < f->channels; ++i) put16(&w, (uint16_t)(i + 1u));
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_config_voice_tx_shmem(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, const ArFormat *f)
{
    if (!f || f->channels < 1u || f->channels > 2u) return 0;
    W w;
    begin(&w, out, capacity, port, AR_IID_VOICE_TX_SHMEM, token, AR_OP_SET_CFG);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, AR_IID_VOICE_TX_SHMEM, PARAM_MEDIA_FORMAT);
    const uint32_t body = align8(12u + 16u + f->channels);
    put32(&w, 1); put32(&w, MEDIA_PCM); put32(&w, body + PARAM_HEADER - 12u);
    put32(&w, f->rate); put16(&w, f->bits); put16(&w, 1); put16(&w, f->bits); put16(&w, f->bits - 1u); put16(&w, 1);
    put16(&w, f->channels);
    channel_map(&w, f->channels);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_open_voice_tap(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token)
{
    static const Module mods[] = {
        {AR_MOD_PCM_CNV,  AR_IID_CAP_CNV,   1u, 1u},
        {AR_MOD_PCM_ENC,  AR_IID_CAP_ENC,   1u, 1u},
        {AR_MOD_RD_SHMEM, AR_IID_CAP_SHMEM, 1u, 0u},
    };
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_GRAPH_OPEN);
    const uint32_t cmd = cmd_payload_start(&w);
    uint32_t at = param_begin(&w, AR_APM_IID, PARAM_SG_CONFIG);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_TAP); put32(&w, 3u);
    put32(&w, PROP_SG_PERF);      put32(&w, 4u); put32(&w, PERF_LOW_LATENCY);
    put32(&w, PROP_SG_DIRECTION); put32(&w, 4u); put32(&w, DIR_TX);
    put32(&w, PROP_SG_SCENARIO);  put32(&w, 4u); put32(&w, SCENARIO_RECORD);
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_CONTAINER_CONFIG);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_TAP); put32(&w, 7u);
    put32(&w, PROP_CONT_CAPS);         put32(&w, 8u); put32(&w, 1u); put32(&w, CONTAINER_GC);
    put32(&w, PROP_CONT_POS);          put32(&w, 4u); put32(&w, POS_STREAM);
    put32(&w, PROP_CONT_STACK);        put32(&w, 4u); put32(&w, STACK);
    put32(&w, PROP_CONT_DOMAIN);       put32(&w, 4u); put32(&w, DOMAIN_ADSP);
    put32(&w, PROP_CONT_PARENT_ID);    put32(&w, 4u); put32(&w, 0xFFFFFFFFu);
    put32(&w, PROP_CONT_HEAP_ID);      put32(&w, 4u); put32(&w, 1u);
    put32(&w, PROP_CONT_PEER_HEAP_ID); put32(&w, 4u); put32(&w, 1u);
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_LIST);
    put32(&w, 1u);
    put32(&w, AR_SG_VOICE_TAP); put32(&w, AR_SG_VOICE_TAP); put32(&w, 3u);
    for (unsigned i = 0; i < 3u; ++i) {put32(&w, mods[i].module); put32(&w, mods[i].iid);}
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_PROP);
    put32(&w, 3u);
    for (unsigned i = 0; i < 3u; ++i) {
        put32(&w, mods[i].iid); put32(&w, 1u); put32(&w, PROP_PORT_INFO); put32(&w, 8u);
        put32(&w, mods[i].inputs); put32(&w, mods[i].outputs);
    }
    param_end(&w, at);
    at = param_begin(&w, AR_APM_IID, PARAM_MODULE_CONN);
    put32(&w, 3u);
    put32(&w, AR_IID_VOICE_SPLITTER); put32(&w, SPLITTER_OUT_PORT_2); put32(&w, AR_IID_CAP_CNV);   put32(&w, IN_PORT);
    put32(&w, AR_IID_CAP_CNV);        put32(&w, OUT_PORT);            put32(&w, AR_IID_CAP_ENC);   put32(&w, IN_PORT);
    put32(&w, AR_IID_CAP_ENC);        put32(&w, OUT_PORT);            put32(&w, AR_IID_CAP_SHMEM); put32(&w, IN_PORT);
    param_end(&w, at);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

/* As the DSP's own client builds it: the region follows the GPR header directly; the command header space trails the packet. */
uint32_t ar_map(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint64_t address, uint32_t bytes)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_MEM_MAP);
    put16(&w, 3); put16(&w, 1); put32(&w, 0);                      /* shared 8-byte-aligned 4 KiB pool, one region, no flags */
    put32(&w, (uint32_t)address); put32(&w, (uint32_t)(address >> 32)); put32(&w, (bytes + 4095u) & ~4095u);
    pad_to(&w, w.n + CMD_HEADER);
    return finish(&w);
}

uint32_t ar_unmap(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t handle)
{
    W w;
    begin(&w, out, capacity, port, AR_APM_IID, token, AR_OP_MEM_UNMAP);
    put32(&w, handle);
    pad_to(&w, w.n + CMD_HEADER);
    return finish(&w);
}

uint32_t ar_write_to(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token,
                     uint32_t dst_iid, uint64_t address, uint32_t handle, uint32_t bytes)
{
    W w;
    begin(&w, out, capacity, port, dst_iid, token, AR_OP_WRITE);
    put32(&w, (uint32_t)address); put32(&w, (uint32_t)(address >> 32)); put32(&w, handle); put32(&w, bytes);
    put32(&w, 0); put32(&w, 0); put32(&w, 0);                      /* no time stamp, no flags */
    put32(&w, 0); put32(&w, 0); put32(&w, 0); put32(&w, 0);         /* no metadata */
    return finish(&w);
}

uint32_t ar_write(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint64_t address, uint32_t handle, uint32_t bytes)
{
    return ar_write_to(out, capacity, port, token, AR_IID_PLAY_SHMEM, address, handle, bytes);
}

uint32_t ar_read(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint64_t address, uint32_t handle, uint32_t bytes)
{
    W w;
    begin(&w, out, capacity, port, AR_IID_CAP_SHMEM, token, AR_OP_READ);
    put32(&w, (uint32_t)address); put32(&w, (uint32_t)(address >> 32)); put32(&w, handle); put32(&w, bytes);
    put32(&w, 0); put32(&w, 0); put32(&w, 0); put32(&w, 0);
    return finish(&w);
}

uint32_t ar_prm_clock(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t clock_id, uint32_t hz)
{
    return ar_prm_clock_attr(out, capacity, port, token, clock_id, hz, 1);
}

uint32_t ar_prm_clock_attr(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t clock_id, uint32_t hz, uint32_t attribute)
{
    W w;
    begin(&w, out, capacity, port, AR_PRM_IID, token, hz ? AR_OP_PRM_REQUEST : AR_OP_PRM_RELEASE);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, AR_PRM_IID, 0x0800102Cu);    /* audio hardware clock */
    put32(&w, 1); put32(&w, clock_id);
    if (hz) {put32(&w, hz); put32(&w, attribute); put32(&w, 0);}    /* frequency, attribute (1 "couple no"), default root */
    set32(&w, at + 8, w.n - at - PARAM_HEADER);                      /* exact size: the reference client does not pad these */
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

uint32_t ar_prm_vote(uint8_t *out, uint32_t capacity, uint32_t port, uint32_t token, uint32_t block, int enable)
{
    W w;
    begin(&w, out, capacity, port, AR_PRM_IID, token, enable ? AR_OP_PRM_REQUEST : AR_OP_PRM_RELEASE);
    const uint32_t cmd = cmd_payload_start(&w);
    const uint32_t at = param_begin(&w, AR_PRM_IID, 0x08001032u);    /* hardware core */
    put32(&w, block);
    set32(&w, at + 8, w.n - at - PARAM_HEADER);
    cmd_payload_end(&w, cmd);
    return finish(&w);
}

int ar_parse(const uint8_t *in, uint32_t length, ArAnswer *a)
{
    GprPacket p;
    for (unsigned i = 0; i < sizeof *a; ++i) ((uint8_t *)a)[i] = 0;
    if (gpr_decode(in, length, &p) != GprOk) return ArBad;
    a->opcode = p.opcode; a->token = p.token; a->src_port = p.src_port;
    const uint8_t *d = p.payload;
    switch (p.opcode) {
    case GPR_OP_BASIC_RESULT:
        if (p.payload_bytes < 8) return ArBad;
        a->result_opcode = le32(d); a->status = le32(d + 4);
        return ArBasicResult;
    case AR_OP_PRM_REQUEST_DONE:
    case AR_OP_PRM_RELEASE_DONE:
        if (p.payload_bytes < 4) return ArBad;
        a->status = le32(d + (p.payload_bytes >= 8 ? 4 : 0));
        return ArPrmDone;
    case GPR_OP_APM_SPF_STATE:
        if (p.payload_bytes < 4) return ArBad;
        a->status = le32(d);
        return ArFrameworkState;
    case AR_OP_RSP_GET_CFG:
        if (p.payload_bytes < 4) return ArBad;
        a->status = le32(d);
        if (p.payload_bytes >= 4u + PARAM_HEADER) {
            const uint32_t pid = le32(d + 8u);
            a->param_err = le32(d + 16u);
            if (pid == PARAM_VCPM_ACTIVE_CAL_KEYS && p.payload_bytes >= 32u) {
                uint32_t n = le32(d + 28u);
                if (n > 4u) n = 4u;
                for (uint32_t i = 0; i < n && 32u + (i + 1u) * 8u <= p.payload_bytes; ++i) {
                    a->cfg_keys[i] = le32(d + 32u + i * 8u);
                    a->cfg_vals[i] = le32(d + 36u + i * 8u);
                    a->cfg_count = i + 1u;
                }
            } else if (pid == PARAM_PATH_DELAY && p.payload_bytes >= 44u) {
                a->cfg_count = 1u;
                a->cfg_keys[0] = le32(d + 28u);
                a->cfg_keys[1] = le32(d + 36u);
                a->cfg_vals[0] = le32(d + 40u);
            } else if (pid != PARAM_VCPM_ACTIVE_CAL_KEYS && pid != PARAM_PATH_DELAY) {
                uint32_t words = (p.payload_bytes - 20u) / 4u;
                if (words > 4u) words = 4u;
                for (uint32_t i = 0; i < words; ++i) {
                    a->cfg_vals[i] = le32(d + 20u + i * 4u);
                }
                a->cfg_count = words;
            }
        }
        return ArGetCfgRsp;
    case AR_OP_MEM_MAP_DONE:
        if (p.payload_bytes < 4) return ArBad;
        a->handle = le32(d);
        return ArMapped;
    case AR_OP_WRITE_DONE:
        if (p.payload_bytes < 16) return ArBad;
        a->address = le32(d) | (uint64_t)le32(d + 4) << 32; a->handle = le32(d + 8); a->status = le32(d + 12);
        return ArWriteDone;
    case AR_OP_READ_DONE:
        if (p.payload_bytes < 20) return ArBad;
        a->status = le32(d); a->address = le32(d + 4) | (uint64_t)le32(d + 8) << 32; a->handle = le32(d + 12); a->data_bytes = le32(d + 16);
        /* SM8650 SPF puts timestamp_lsw at d + 20; captured PCM starts at buffer offset 0. */
        a->offset = 0;
        return ArReadDone;
    default:
        return ArUnknown;
    }
}
