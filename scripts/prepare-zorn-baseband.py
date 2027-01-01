# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Add the on-chip MPSS lifecycle to an out-of-tree QcomBaseband translation unit."""
from pathlib import Path


def prepare_qmux_header(source: Path) -> str:
    text = (source / 'coachz_bb_qmux.h').read_text()

    def replace_once(anchor, replacement):
        nonlocal text
        if text.count(anchor) != 1:
            raise ValueError('QcomBaseband qmux header anchor changed: ' + anchor)
        text = text.replace(anchor, replacement)

    replace_once(
        '#define CBQ_MAX_CLIENTS 64u\n',
        '#define CBQ_MAX_CLIENTS 128u\n',
    )
    replace_once(
        'static inline int cbq_private_service(uint32_t service) { return service >= 0xe1u && service <= 0xeau; }',
        'static inline int cbq_private_service(uint32_t service) { return service == 0x2cu || (service >= 0xe1u && service <= 0xeau); }',
    )
    return text


def prepare_sahara_header(source: Path) -> str:
    text = (source / 'coachz_bb_sahara.h').read_text()

    def replace_once(anchor, replacement):
        nonlocal text
        if text.count(anchor) != 1:
            raise ValueError('QcomBaseband sahara header anchor changed: ' + anchor)
        text = text.replace(anchor, replacement)

    replace_once(
        '#define CBS_CHIP_ID 0x009540e1u',
        '#define CBS_CHIP_ID 0x001F30E1u',
    )
    replace_once(
        'static const uint8_t cbs_default_pk_hash[32] = { 0xcc, 0x31, 0x53, 0xa8, 0x02, 0x93, 0x93, 0x9b, 0x90, 0xd0, 0x2d, 0x3b, 0xf8, 0xb2, 0x3e, 0x02, 0x92, 0xe4, 0x52, 0xfe, 0xf6, 0x62, 0xc7, 0x49, 0x98, 0x42, 0x1a, 0xda, 0xd4, 0x2a, 0x38, 0x0f };',
        'static const uint8_t cbs_default_pk_hash[48] = { 0 };',
    )
    return text


def prepare(source: Path) -> str:
    text = (source / 'coachz_baseband.cpp').read_text()

    def insert(anchor, body):
        nonlocal text
        if text.count(anchor) != 1:
            raise ValueError('QcomBaseband publication changed: ' + anchor)
        text = text.replace(anchor, body + anchor)

    # Called only by the QRTR owner after NAS and DMS are polled. The
    # services returned by bb_publish live for the entire kernel session.
    insert('template <class Service>\nstatic Service *bb_publish', r"""
static IOService *zorn_baseband;
static IOService *zorn_control;

// Same transition as QcomSdx70Baseband CommCenterBootState.inc.
// Do not send messages under bb_lock or repeat alive on each poll.
extern "C" void zorn_baseband_bootstage(unsigned stage)
{
    if (!zorn_control || stage == zorn_stage) return;
    zorn_control->setProperty("BasebandInReset", stage == 0u ? kOSBooleanTrue : kOSBooleanFalse);
    if (!zorn_control->setProperty("bootstage", uint64_t(stage), 32)) return;
    zorn_stage = stage;
    if (stage == 3 && zorn_baseband) zorn_baseband->messageClients(0xe3ff8001u);
    else if (stage == 0 && zorn_baseband) zorn_baseband->messageClients(0xe3ff8000u);
    printf("ZORN baseband: bootstage=%u\n", stage);
}

""")
    # The router publishes services only after the first verified ONLINE.
    # Install the property before the first synchronous IOKit match.
    insert('  service->registerService();', r"""  if (OSDynamicCast(AppleBaseband, service)) zorn_baseband = service;
  if (OSDynamicCast(AppleBasebandPCIControl, service)) {
    zorn_control = service;
    zorn_stage = 3;
    service->setProperty("BasebandInReset", kOSBooleanFalse);
    service->setProperty("bootstage", uint64_t{3}, 32);
  }
""")

    def replace_once(anchor, replacement):
        nonlocal text
        if text.count(anchor) != 1:
            raise ValueError('QcomBaseband anchor changed: ' + anchor)
        text = text.replace(anchor, replacement)

    # Port async Sahara channel start completion and method logging from
    # UniXNU/drivers/QcomSdx70Baseband/wds-bridge/baseband/coachz_baseband.cpp.
    replace_once(
        'static thread_call_t bb_complete_call;\n',
        'static thread_call_t bb_complete_call;\n'
        'static thread_call_t bb_sahara_start_call;\n'
        'struct bb_sahara_start_completion {\n'
        '  OSAsyncReference64 reference;\n'
        '  uint64_t ready_at;\n'
        '  uint32_t generation;\n'
        '  uint32_t direction;\n'
        '  IOReturn status;\n'
        '};\n'
        'static bb_sahara_start_completion bb_sahara_starts[8];\n'
        'static unsigned bb_sahara_start_count;\n',
    )
    insert(
        'static void bb_init(void)',
        'static void bb_complete_sahara_start(thread_call_param_t, thread_call_param_t);\n\n',
    )
    replace_once(
        '  bb_complete_call = thread_call_allocate(bb_complete, nullptr);\n',
        '  bb_complete_call = thread_call_allocate(bb_complete, nullptr);\n'
        '  bb_sahara_start_call = thread_call_allocate(bb_complete_sahara_start, nullptr);\n',
    )
    replace_once(
        '  static IOReturn send(OSAsyncReference64 reference, IOReturn result, io_user_reference_t *args, UInt32 count)\n'
        '  {\n'
        '    return sendAsyncResult64(reference, result, args, count);\n'
        '  }\n',
        '  static IOReturn send(OSAsyncReference64 reference, IOReturn result, io_user_reference_t *args, UInt32 count)\n'
        '  {\n'
        '    return sendAsyncResult64(reference, result, args, count);\n'
        '  }\n'
        '  static void release(OSAsyncReference64 reference)\n'
        '  {\n'
        '    releaseAsyncReference64(reference);\n'
        '  }\n',
    )
    insert(
        'static void bb_finish_read(bb_read *read, IOReturn result, const uint8_t *data, uint32_t len)',
        r"""// The stock channel start owns an async completion. Finish after leaving the user-client method.
static void bb_complete_sahara_start(thread_call_param_t, thread_call_param_t)
{
  for (;;) {
    IOLockLock(bb_lock);
    if (!bb_sahara_start_count) {
      IOLockUnlock(bb_lock);
      return;
    }
    const uint64_t deadline = bb_sahara_starts[0].ready_at;
    uint64_t now;
    clock_get_uptime(&now);
    if (now < deadline) {
      thread_call_enter_delayed(bb_sahara_start_call, deadline);
      IOLockUnlock(bb_lock);
      return;
    }
    bb_sahara_start_completion completion = bb_sahara_starts[0];
    memmove(bb_sahara_starts, bb_sahara_starts + 1, --bb_sahara_start_count * sizeof completion);
    const bb_channel &channel = bb_ch[CBH_SAHARA];
    if (!channel.owner || channel.opens != completion.generation) completion.status = kIOReturnAborted;
    IOLockUnlock(bb_lock);

    const IOReturn sent = CoachzBasebandAsync::send(completion.reference, completion.status, nullptr, 0);
    CoachzBasebandAsync::release(completion.reference);
    static unsigned seen;
    if (__atomic_fetch_add(&seen, 1, __ATOMIC_RELAXED) < 24) {
      printf("COACHZ baseband: sahara start direction=%u status=0x%x send=0x%x\n",
             completion.direction, unsigned(completion.status), unsigned(sent));
    }
  }
}

static IOReturn bb_queue_sahara_start(IOExternalMethodArguments *args, void *owner)
{
  if (args->scalarInputCount != 1 || args->scalarInput[0] > 1) return kIOReturnBadArgument;
  if (!bb_sahara_start_call) return kIOReturnNoResources;
  IOLockLock(bb_lock);
  const bb_channel &channel = bb_ch[CBH_SAHARA];
  if (channel.owner != owner || bb_sahara_start_count == sizeof bb_sahara_starts / sizeof *bb_sahara_starts) {
    IOLockUnlock(bb_lock);
    return kIOReturnNoResources;
  }
  bb_sahara_start_completion &completion = bb_sahara_starts[bb_sahara_start_count++];
  memset(&completion, 0, sizeof completion);
  memcpy(completion.reference, args->asyncReference, sizeof(io_user_reference_t) *
         (args->asyncReferenceCount < kOSAsyncRef64Count ? args->asyncReferenceCount : kOSAsyncRef64Count));
  completion.generation = channel.opens;
  completion.direction = (uint32_t)args->scalarInput[0];
  completion.status = kIOReturnSuccess;
  clock_interval_to_deadline(1, kMillisecondScale, &completion.ready_at);
  thread_call_enter_delayed(bb_sahara_start_call, bb_sahara_starts[0].ready_at);
  IOLockUnlock(bb_lock);
  return kIOReturnSuccess;
}

static void bb_cancel_sahara_start(IOExternalMethodArguments *args, void *owner)
{
  if (args->scalarInputCount != 1 || args->scalarInput[0] > 1) return;
  IOLockLock(bb_lock);
  const bb_channel &channel = bb_ch[CBH_SAHARA];
  if (channel.owner == owner) {
    for (unsigned i = 0; i < bb_sahara_start_count; ++i) {
      bb_sahara_start_completion &entry = bb_sahara_starts[i];
      if (entry.generation == channel.opens && entry.direction == args->scalarInput[0])
        entry.status = kIOReturnAborted;
    }
  }
  IOLockUnlock(bb_lock);
}

""",
    )
    replace_once(
        '  if (!args) return kIOReturnBadArgument;\n'
        '  switch (selector) {\n',
        '  if (!args) return kIOReturnBadArgument;\n'
        '  if (fChannel == CBH_SAHARA) {\n'
        '    static unsigned seen;\n'
        '    if (__atomic_fetch_add(&seen, 1, __ATOMIC_RELAXED) < 48) {\n'
        '      printf("COACHZ baseband: sahara method=%u async=%u scalars=%u input=%u output=%u\\n",\n'
        '             selector, bb_async(args), args->scalarInputCount, args->structureInputSize,\n'
        '             args->structureOutputDescriptor ? (uint32_t)args->structureOutputDescriptor->getLength()\n'
        '                                             : args->structureOutputSize);\n'
        '    }\n'
        '  }\n'
        '  switch (selector) {\n',
    )
    replace_once(
        '  case 6:     // abort channel: pending reads end\n'
        '    bb_abort_reads(fChannel, this, kIOReturnAborted);\n',
        '  case 6:     // abort channel: pending reads end\n'
        '    if (fChannel == CBH_SAHARA) bb_cancel_sahara_start(args, this);\n'
        '    bb_abort_reads(fChannel, this, kIOReturnAborted);\n',
    )
    replace_once(
        '  case 7:     // start channel\n'
        '  case 9:     // map shared memory: nothing here reads it\n',
        '  case 7:     // start channel\n'
        '    if (fChannel == CBH_SAHARA && bb_async(args)) return bb_queue_sahara_start(args, this);\n'
        '    if (bb_async(args)) bb_reply(args, kIOReturnSuccess, 0);\n'
        '    return kIOReturnSuccess;\n'
        '  case 9:     // map shared memory: nothing here reads it\n',
    )

    # Mark data format ready when ZornMpssQmi already executed DPM Open + WDA Set Data Format.
    insert(
        'static void bb_data_start(void)\n',
        r"""static uint8_t zorn_data_ready_pending;

static void zorn_apply_data_ready_locked(void)
{
  bb_data.step = CBD_DONE;
  bb_data.has_dpm = 1;
  bb_data.has_wda = 1;
  bb_data.dpm_error = 0;
  bb_data.wda_error = 0;
  bb_data.dap_index = 0;
  bb_data.llp = CBD_LLP_RAW_IP;
  bb_data.ul_dap = cbd_daps[0];
  bb_data.dl_dap = cbd_daps[0];
  bb_data.dl_datagrams = CBD_DL_MAX_DATAGRAMS;
  bb_data.dl_size = CBD_DL_MAX_SIZE;
}

extern "C" void zorn_baseband_data_ready(void)
{
  if (!bb_lock) { zorn_data_ready_pending = 1; return; }
  IOLockLock(bb_lock);
  zorn_data_ready_pending = 1;
  zorn_apply_data_ready_locked();
  IOLockUnlock(bb_lock);
  printf("ZORN baseband: data format ready (llp=%u dap=%u)\n", bb_data.llp, bb_data.dl_dap);
}

""",
    )
    replace_once(
        'static void bb_data_start(void)\n'
        '{\n'
        '  if (bb_data.step != CBD_IDLE) return;\n',
        'static void bb_data_start(void)\n'
        '{\n'
        '  if (zorn_data_ready_pending) { zorn_apply_data_ready_locked(); return; }\n'
        '  if (bb_data.step != CBD_IDLE) return;\n',
    )

    # Port MFSE (0x2c) sync handler from QcomSdx70Baseband to avoid the 9s RFS sync watchdog reset.
    replace_once(
        '  // Carrier bundle files (coachz_bb_data.h): accepted and dropped, each segment acknowledged with the next segment number.\n',
        r"""  // Ported from QcomSdx70Baseband coachz_baseband.cpp (MFSE 0x2c).
  const bool mfse_sync = r.service == 0x2cu && message == 0x0020u;
  if (mfse_sync || (r.service == 0x2cu && message == 0x0800u)) {
    static const uint8_t kNoSync[7] = { 0x11, 4, 0, 0x1f, 0, 0, 0 };
    const uint32_t n = cbq_private_answer(sdu, r.service, r.cid, mfse_sync ? 0x1fu : 0u,
                                          mfse_sync ? kNoSync : nullptr, mfse_sync ? 7u : 0u,
                                          bb_out, sizeof bb_out);
    if (n) bb_push(channel, bb_out, n);
    return 1;
  }
  // Carrier bundle files (coachz_bb_data.h): accepted and dropped, each segment acknowledged with the next segment number.
""",
    )

    # Log any remaining CTL GET_CLIENT_ID rejected as CBQ_ERR_INVALID_SERVICE_TYPE.
    replace_once(
        '  case CBQ_TO_HOST:\n'
        '    bb_push(channel, bb_out, r.len);\n',
        r"""  case CBQ_TO_HOST:
    if (!r.service && len >= CBQ_HDR + CBQ_CTL_HDR && data[4] == 0 &&
        cbq_rd16(data + CBQ_HDR + 2) == CBQ_CTL_GET_CLIENT_ID &&
        r.len >= CBQ_HDR + CBQ_CTL_HDR + 7 &&
        cbq_rd16(bb_out + CBQ_HDR + CBQ_CTL_HDR + 5) == CBQ_ERR_INVALID_SERVICE_TYPE) {
      static unsigned inv_svc_seen;
      if (__atomic_fetch_add(&inv_svc_seen, 1, __ATOMIC_RELAXED) < 32) {
        uint32_t vlen = 0;
        const uint8_t *sv = cbq_tlv(data + CBQ_HDR + CBQ_CTL_HDR, len - (CBQ_HDR + CBQ_CTL_HDR), 0x01, &vlen);
        printf("ZORN baseband: CTL GET_CLIENT_ID rejected invalid service 0x%x\n",
               (sv && vlen >= 1) ? (unsigned)sv[0] : 0xffu);
      }
    }
    bb_push(channel, bb_out, r.len);
""",
    )

    # Per-subscription QMI_NAS (0x03) client multiplexer so iOS 26 CommCenter's
    # 12+ concurrent NAS clients share at most 2 internal MPSS QRTR ports.
    insert(
        'static void bb_to_modem(const struct cbq_result &r, const uint8_t *sdu)\n',
        r"""struct zorn_nas_relay {
  uint16_t modem_txn, host_txn, msg_id;
  uint8_t used, sub, host_slot, host_channel, host_cid;
  uint32_t sent_ms;
};
static int bb_nas_mux_slot[2] = { -1, -1 };
static uint32_t bb_nas_host_owner[CBQ_MAX_CLIENTS];
static uint8_t bb_nas_host_sub[CBQ_MAX_CLIENTS];
static uint32_t bb_nas_host_mask[CBQ_MAX_CLIENTS];
static uint8_t bb_nas_host_reg_any[CBQ_MAX_CLIENTS];
static uint8_t bb_nas_host_ev[CBQ_MAX_CLIENTS];
static zorn_nas_relay bb_nas_relays[128];
static uint16_t bb_nas_next_txn = 1;

static void zorn_nas_promote_nr_domain(uint8_t *sdu, uint32_t bytes, uint8_t sub)
{
  if (sub >= 2u) return;
  const uint16_t msg = cbd_rd16(sdu + 3);
  if (msg != 0x004du && msg != 0x004eu) return;
  const uint32_t off = (msg == 0x004du) ? 0x4au : 0x4cu;
  uint8_t *nr_info = nullptr;
  uint8_t *lte_info = nullptr;
  bool nr_srv = false;
  bool lte_srv = false;
  for (uint32_t at = 7u; at + 3u <= bytes;) {
    const uint32_t t = sdu[at], z = cbd_rd16(sdu + at + 1);
    at += 3u;
    if (z > bytes - at) return;
    if (t == off && z == 3u) nr_srv = (sdu[at] == 2u);
    else if (t == off + 1u && z >= 4u) nr_info = sdu + at;
    else if (t == 0x14u && z == 3u) lte_srv = (sdu[at] == 2u);
    else if (t == 0x19u && z >= 4u) lte_info = sdu + at;
    at += z;
  }
  if (nr_srv && nr_info) {
    if (nr_info[0] == 1u && nr_info[1] == 2u) nr_info[1] = 3u;
    if (nr_info[2] == 1u && nr_info[3] == 2u) nr_info[3] = 3u;
  }
  if (lte_srv && lte_info) {
    bool lte_promoted = false;
    if (lte_info[0] == 1u && lte_info[1] == 2u) { lte_info[1] = 3u; lte_promoted = true; }
    if (lte_info[2] == 1u && lte_info[3] == 2u) { lte_info[3] = 3u; lte_promoted = true; }
    if (lte_promoted) {
      static unsigned lte_prom_seen;
      if (__atomic_fetch_add(&lte_prom_seen, 1, __ATOMIC_RELAXED) < 16u)
        printf("ZORN NAS lte promote: msg=0x%x sub=%u dom 2->3\n", msg, sub);
    }
  }
}

static uint32_t zorn_nas_sanitize_sig_info(uint8_t *sdu, uint32_t size)
{
  if (!sdu || size < 7u || size > 256u) return size;
  const uint16_t msg_id = cbd_rd16(sdu + 3);
  const bool sig_rsp = sdu[0] == CBQ_QMI_RESPONSE && msg_id == 0x004fu && !cbd_error(sdu, size);
  const bool sig_ind = sdu[0] == CBQ_QMI_INDICATION && msg_id == 0x0051u;
  if ((!sig_rsp && !sig_ind) || 7u + cbd_rd16(sdu + 5) != size) return size;
  uint32_t lte_len = 0, nr_len = 0;
  const uint8_t *lte = cbd_find(sdu, size, 0x14u, &lte_len);
  const uint8_t *nr = cbd_find(sdu, size, 0x17u, &nr_len);
  const int lte_rsrp = (lte && lte_len == 6u) ? int(int16_t(cbd_rd16(lte + 2u))) : 32767;
  const int nr_rsrp = (nr && nr_len == 4u) ? int(int16_t(cbd_rd16(nr))) : 32767;
  const bool lte_valid = lte && lte_len == 6u && lte_rsrp >= -160 && lte_rsrp <= -40;
  const bool nr_valid = nr && nr_len == 4u && nr_rsrp >= -160 && nr_rsrp <= -40;
  if (!lte_valid && !nr_valid) return size;
  uint8_t tmp[256];
  memcpy(tmp, sdu, 7u);
  uint32_t used = 7u;
  for (uint32_t at = 7u; at + 3u <= size;) {
    const uint32_t t = sdu[at], z = cbd_rd16(sdu + at + 1);
    at += 3u;
    if (z > size - at) return size;
    const bool drop = (t == 0x14u && !lte_valid) ||
                      ((t == 0x17u || t == 0x18u) && !nr_valid);
    if (!drop) {
      if (used + 3u + z > sizeof tmp) return size;
      tmp[used] = uint8_t(t);
      cbd_wr16(tmp + used + 1u, uint16_t(z));
      memcpy(tmp + used + 3u, sdu + at, z);
      used += 3u + z;
    }
    at += z;
  }
  if (used < size && used > 7u) {
    memcpy(sdu, tmp, used);
    cbd_wr16(sdu + 5, uint16_t(used - 7u));
    static unsigned san_seen;
    if (__atomic_fetch_add(&san_seen, 1, __ATOMIC_RELAXED) < 24u)
      printf("ZORN NAS sig sanitize: msg=0x%x %u->%u lte_v=%u nr_v=%u\n",
             msg_id, size, used, unsigned(lte_valid), unsigned(nr_valid));
    return used;
  }
  return size;
}

static int bb_nas_mux_host_to_modem(const struct cbq_result &r, const uint8_t *sdu)
{
  if (r.service != CBD_SVC_NAS || r.len < CBQ_SDU_HDR || !cbd_sdu_ok(sdu, r.len)) return 0;
  const uint32_t host_slot = r.local_port - CBQ_PORT_BASE;
  if (host_slot >= CBQ_MAX_CLIENTS || r.len > sizeof bb_fix) return 1;
  const uint32_t owner = 1u + r.cid + (uint32_t(r.channel) << 8);
  if (bb_nas_host_owner[host_slot] != owner) {
    bb_nas_host_owner[host_slot] = owner;
    bb_nas_host_sub[host_slot] = 0;
    bb_nas_host_mask[host_slot] = 0;
    bb_nas_host_reg_any[host_slot] = 0;
    bb_nas_host_ev[host_slot] = 0;
  }
  const uint16_t host_txn = cbd_rd16(sdu + 1);
  const uint16_t msg_id = cbd_rd16(sdu + 3);
  // Ported from QcomSdx70Baseband coachz_baseband.cpp: keep Apple-private NAS extensions off MPSS.
  const bool vendor_hint = msg_id == 0x0033u &&
    ((r.len == 11u && (sdu[7] == 0xa7u || sdu[7] == 0xa8u || sdu[7] == 0x34u)) ||
     (r.len == 18u && sdu[7] == 0x2eu && cbd_rd16(sdu + 8) == 4u && sdu[14] == 0xa4u) ||
     (r.len == 23u && sdu[7] == 0xa5u && cbd_rd16(sdu + 8) == 1u && sdu[11] == 0xa4u &&
      cbd_rd16(sdu + 12) == 1u && sdu[15] == 0xa6u && cbd_rd16(sdu + 16) == 5u));
  const bool apple_ext = msg_id == 0x5556u || msg_id == 0x5557u ||
                         msg_id == 0x5562u || msg_id == 0x5569u ||
                         (r.len == 7u && !cbd_rd16(sdu + 5) &&
                          (msg_id == 0x0073u || msg_id == 0x0110u));
  if (msg_id == 0x0099u || vendor_hint || apple_ext) {
    const bool ok_hint = vendor_hint && r.len == 11u && sdu[7] == 0xa8u;
    const uint32_t n = cbq_private_answer(sdu, r.service, r.cid,
                                          ok_hint ? 0u : CBQ_ERR_NOT_SUPPORTED,
                                          nullptr, 0, bb_out, sizeof bb_out);
    if (n) bb_push(r.channel ? CBH_QMUX2 : CBH_QMUX1, bb_out, n);
    return 1;
  }
  if (msg_id == 0x0045u) {
    uint32_t vlen = 0;
    const uint8_t *v = cbd_find(sdu, r.len, 0x01, &vlen);
    if (v && vlen == 1 && v[0] <= 1) bb_nas_host_sub[host_slot] = v[0];
  }
  const uint8_t sub = bb_nas_host_sub[host_slot] ? 1u : 0u;
  if (bb_nas_mux_slot[sub] < 0)
    bb_nas_mux_slot[sub] = cbq_client_alloc(&bb_qmux, CBQ_INTERNAL, CBD_SVC_NAS);
  if (bb_nas_mux_slot[sub] < 0) return 1;
  if (msg_id == 0x0045u) {
    static unsigned bind_seen;
    if (__atomic_fetch_add(&bind_seen, 1, __ATOMIC_RELAXED) < 16)
      printf("ZORN NAS mux bind: cid=%u sub=%u mux_slot=%d\n", r.cid, sub, bb_nas_mux_slot[sub]);
  }
  if (sub == 0u && msg_id == 0x006cu) {
    static unsigned cfg6c_seen;
    const unsigned n = __atomic_fetch_add(&cfg6c_seen, 1, __ATOMIC_RELAXED);
    if (n < 4u) {
      char line[224];
      unsigned part = 0u;
      int off = snprintf(line, sizeof line, "ZORN NAS cfg0x6c #%u.%u cid=%u len=%u:", n + 1u, part, r.cid, r.len);
      for (uint32_t at = 7u; at + 3u <= r.len;) {
        const uint32_t t = sdu[at], l = cbd_rd16(sdu + at + 1u);
        at += 3u;
        if (l > r.len - at) break;
        char entry[64];
        int eoff = snprintf(entry, sizeof entry, " %02x:%u=", t, l);
        for (uint32_t bi = 0; bi < l && bi < 12u && eoff > 0 && eoff < int(sizeof entry) - 4; ++bi)
          eoff += snprintf(entry + eoff, sizeof entry - size_t(eoff), "%02x", sdu[at + bi]);
        if (l > 12u && eoff > 0 && eoff < int(sizeof entry) - 2)
          eoff += snprintf(entry + eoff, sizeof entry - size_t(eoff), "+");
        if (off > 0 && off + eoff >= 188) {
          printf("%s\n", line);
          ++part;
          off = snprintf(line, sizeof line, "ZORN NAS cfg0x6c #%u.%u:", n + 1u, part);
        }
        if (off > 0 && off + eoff < int(sizeof line) - 1)
          off += snprintf(line + off, sizeof line - size_t(off), "%s", entry);
        at += l;
      }
      printf("%s\n", line);
    }
  }
  if (msg_id == 0x0002u) bb_nas_host_ev[host_slot] = 1;
  uint32_t tx_len = r.len;
  if (msg_id == 0x0003u) {
    // Filter Apple-private indication TLVs (ported from CommCenterNasState.inc).
    memcpy(bb_fix, sdu, 7u);
    uint32_t used = 7u;
    const uint32_t end = 7u + cbd_rd16(sdu + 5);
    for (uint32_t at = 7u; at + 3u <= end; at += 3u + cbd_rd16(sdu + at + 1)) {
      const uint32_t t = sdu[at];
      const uint32_t l = cbd_rd16(sdu + at + 1);
      if ((t >= 0x10u && t <= 0x20u && t != 0x11u && t != 0x16u && l == 1u) ||
          (t == 0x21u && l == 2u)) {
        const uint32_t wrote = cbd_tlv(bb_fix + used, sizeof bb_fix - used, t, sdu + at + 3u, l);
        if (!wrote) return 1;
        used += wrote;
        if (t >= 0x10u && t <= 0x20u && l == 1u) {
          const uint32_t bit = 1u << (t - 0x10u);
          if (sdu[at + 3u]) bb_nas_host_mask[host_slot] |= bit;
          else bb_nas_host_mask[host_slot] &= ~bit;
        }
      }
    }
    if (r.len > 7u && used == 7u) {
      const uint32_t n = cbq_private_answer(sdu, r.service, r.cid, CBQ_ERR_NOT_SUPPORTED,
                                            nullptr, 0, bb_out, sizeof bb_out);
      if (n) bb_push(r.channel ? CBH_QMUX2 : CBH_QMUX1, bb_out, n);
      return 1;
    }
    bb_nas_host_reg_any[host_slot] = 1;
    uint32_t union_mask = 0;
    for (uint32_t i = 0; i < CBQ_MAX_CLIENTS; ++i) {
      const auto &cl = bb_qmux.client[i];
      if (cl.used && cl.channel < CBQ_CHANNELS && cl.service == CBD_SVC_NAS &&
          bb_nas_host_owner[i] == (1u + cl.cid + (uint32_t(cl.channel) << 8)) &&
          (bb_nas_host_sub[i] ? 1u : 0u) == sub) {
        union_mask |= bb_nas_host_mask[i];
      }
    }
    for (uint32_t at = 7u; at + 3u <= used; at += 3u + cbd_rd16(bb_fix + at + 1)) {
      const uint32_t t = bb_fix[at];
      const uint32_t l = cbd_rd16(bb_fix + at + 1);
      if (t >= 0x10u && t <= 0x20u && l == 1u && bb_fix[at + 3u] == 0 &&
          (union_mask & (1u << (t - 0x10u)))) {
        bb_fix[at + 3u] = 1;
      }
    }
    cbd_wr16(bb_fix + 5, used - 7u);
    tx_len = used;
  } else {
    memcpy(bb_fix, sdu, r.len);
  }
  const uint32_t now = bb_now_ms();
  int rslot = -1;
  int stale = -1;
  int oldest = 0;
  for (int i = 0; i < 128; ++i) {
    if (!bb_nas_relays[i].used) { rslot = i; break; }
    if (stale < 0 && now - bb_nas_relays[i].sent_ms >= 5000u) stale = i;
    if (now - bb_nas_relays[i].sent_ms > now - bb_nas_relays[oldest].sent_ms) oldest = i;
  }
  if (rslot < 0) rslot = stale >= 0 ? stale : oldest;
  if (++bb_nas_next_txn == 0) bb_nas_next_txn = 1;
  const uint16_t modem_txn = bb_nas_next_txn;
  bb_nas_relays[rslot] = { modem_txn, host_txn, msg_id, 1, sub,
                           (uint8_t)host_slot, r.channel, r.cid, now };
  cbd_wr16(bb_fix + 1, modem_txn);
  bb_queue_tx(CBQ_PORT_BASE + (uint32_t)bb_nas_mux_slot[sub], r.node, r.port, bb_fix, tx_len);
  return 1;
}

static void bb_nas_mux_modem_to_host(uint8_t sub, const uint8_t *sdu, uint32_t size)
{
  if (size < CBQ_SDU_HDR || !cbd_sdu_ok(sdu, size)) return;
  const uint16_t msg_id = cbd_rd16(sdu + 3);
  const bool promote = (sdu[0] == CBQ_QMI_RESPONSE && msg_id == 0x004du && !cbd_error(sdu, size)) ||
                       (sdu[0] == CBQ_QMI_INDICATION && msg_id == 0x004eu);
  if (sdu[0] == CBQ_QMI_RESPONSE) {
    const uint16_t modem_txn = cbd_rd16(sdu + 1);
    for (int i = 0; i < 128; ++i) {
      auto &e = bb_nas_relays[i];
      if (!e.used || e.sub != sub || e.modem_txn != modem_txn || e.msg_id != msg_id) continue;
      e.used = 0;
      const auto &cl = bb_qmux.client[e.host_slot];
      if (cl.used && cl.service == CBD_SVC_NAS && cl.channel == e.host_channel &&
          cl.cid == e.host_cid && size + CBQ_HDR <= sizeof bb_out) {
        const uint32_t err = cbd_error(sdu, size);
        if (err) {
          static unsigned err_seen;
          if (__atomic_fetch_add(&err_seen, 1, __ATOMIC_RELAXED) < 24)
            printf("ZORN NAS mux rsp err: sub=%u cid=%u msg=0x%x err=0x%x\n",
                   sub, e.host_cid, msg_id, err);
        }
        memcpy(bb_out + CBQ_HDR, sdu, size);
        if (promote) {
          zorn_nas_promote_nr_domain(bb_out + CBQ_HDR, size, sub);
          xigua_nas_ims_pref_promote_nr_vops(bb_out + CBQ_HDR, size);
        }
        const uint32_t out_size = zorn_nas_sanitize_sig_info(bb_out + CBQ_HDR, size);
        cbq_frame_header(bb_out, out_size, CBD_SVC_NAS, e.host_cid);
        cbq_wr16(bb_out + CBQ_HDR + 1, e.host_txn);
        bb_push(e.host_channel ? CBH_QMUX2 : CBH_QMUX1, bb_out, CBQ_HDR + out_size);
      }
      break;
    }
  } else if (sdu[0] == CBQ_QMI_INDICATION && size + CBQ_HDR <= sizeof bb_out) {
    for (uint32_t h = 0; h < CBQ_MAX_CLIENTS; ++h) {
      const auto &cl = bb_qmux.client[h];
      if (!cl.used || cl.channel >= CBQ_CHANNELS || cl.service != CBD_SVC_NAS) continue;
      if (bb_nas_host_owner[h] != (1u + cl.cid + (uint32_t(cl.channel) << 8))) continue;
      if ((bb_nas_host_sub[h] ? 1u : 0u) != sub) continue;
      bool want = false;
      switch (msg_id) {
      case 0x0002u: want = bb_nas_host_ev[h] != 0; break;
      case 0x0024u: want = (bb_nas_host_mask[h] & (1u << (0x13u - 0x10u))) != 0; break;
      case 0x004eu: want = (bb_nas_host_mask[h] & (1u << (0x18u - 0x10u))) != 0; break;
      case 0x0051u: want = (bb_nas_host_mask[h] & (1u << (0x19u - 0x10u))) != 0; break;
      case 0x0040u: want = (bb_nas_host_mask[h] & (1u << (0x1eu - 0x10u))) != 0; break;
      default:      want = bb_nas_host_reg_any[h] != 0; break;
      }
      if (!want) continue;
      memcpy(bb_out + CBQ_HDR, sdu, size);
      if (promote) {
        zorn_nas_promote_nr_domain(bb_out + CBQ_HDR, size, sub);
        xigua_nas_ims_pref_promote_nr_vops(bb_out + CBQ_HDR, size);
      }
      const uint32_t out_size = zorn_nas_sanitize_sig_info(bb_out + CBQ_HDR, size);
      cbq_frame_header(bb_out, out_size, CBD_SVC_NAS, cl.cid);
      bb_push(cl.channel ? CBH_QMUX2 : CBH_QMUX1, bb_out, CBQ_HDR + out_size);
    }
  }
  if (sub == 0u && ((sdu[0] == CBQ_QMI_RESPONSE && msg_id == 0x004fu && !cbd_error(sdu, size)) ||
                    (sdu[0] == CBQ_QMI_INDICATION && msg_id == 0x0051u))) {
    uint32_t lte_len = 0, nr_len = 0, nr_q_len = 0;
    const uint8_t *lte = cbd_find(sdu, size, 0x14u, &lte_len);
    const uint8_t *nr = cbd_find(sdu, size, 0x17u, &nr_len);
    const uint8_t *nr_q = cbd_find(sdu, size, 0x18u, &nr_q_len);
    const int lte_rssi = (lte && lte_len == 6u) ? int(int8_t(lte[0])) : 32767;
    const int lte_rsrq = (lte && lte_len == 6u) ? int(int8_t(lte[1])) : 32767;
    const int lte_rsrp = (lte && lte_len == 6u) ? int(int16_t(cbd_rd16(lte + 2u))) : 32767;
    const int lte_snr = (lte && lte_len == 6u) ? int(int16_t(cbd_rd16(lte + 4u))) : 32767;
    const int nr_rsrp = (nr && nr_len == 4u) ? int(int16_t(cbd_rd16(nr))) : 32767;
    const int nr_snr = (nr && nr_len == 4u) ? int(int16_t(cbd_rd16(nr + 2u))) : 32767;
    const int nr_rsrq = (nr_q && nr_q_len == 2u) ? int(int16_t(cbd_rd16(nr_q))) : 32767;
    static int last_lte = 32766, last_nr = 32766;
    static unsigned sig_seen;
    if ((lte_rsrp != last_lte || nr_rsrp != last_nr) && sig_seen < 24u) {
      last_lte = lte_rsrp;
      last_nr = nr_rsrp;
      ++sig_seen;
      printf("ZORN NAS sig: msg=0x%x lte=(%d,%d,%d,%d) nr=(%d,%d,%d)\n",
             msg_id, lte_rssi, lte_rsrq, lte_rsrp, lte_snr, nr_rsrp, nr_snr, nr_rsrq);
    }
    if (lte && lte_len == 6u && lte_rsrp >= -160 && lte_rsrp <= -40) {
      static uint16_t last_lm;
      static int last_lrssi = 32766, last_lrsrq = 32766, last_lrsrp = 32766, last_lsnr = 32766;
      static unsigned lte_sig_seen;
      if ((msg_id != last_lm || lte_rssi != last_lrssi || lte_rsrq != last_lrsrq ||
           lte_rsrp != last_lrsrp || lte_snr != last_lsnr) && lte_sig_seen < 24u) {
        last_lm = msg_id; last_lrssi = lte_rssi; last_lrsrq = lte_rsrq;
        last_lrsrp = lte_rsrp; last_lsnr = lte_snr;
        ++lte_sig_seen;
        char tlvs[96];
        int toff = 0;
        tlvs[0] = '\0';
        for (uint32_t at = 7u; at + 3u <= size && toff < int(sizeof tlvs) - 12;) {
          const uint32_t t = sdu[at], z = cbd_rd16(sdu + at + 1u);
          at += 3u;
          if (z > size - at) break;
          toff += snprintf(tlvs + toff, sizeof tlvs - size_t(toff), "%s%02x:%u", toff ? "," : "", t, z);
          at += z;
        }
        printf("ZORN NAS sig lte: msg=0x%x raw=%u tlvs=%s rssi=%d rsrq=%d rsrp=%d snr=%d nr=(%d,%d,%d)\n",
               msg_id, size, tlvs, lte_rssi, lte_rsrq, lte_rsrp, lte_snr, nr_rsrp, nr_snr, nr_rsrq);
      }
    }
  }
  if (sub == 0u && ((sdu[0] == CBQ_QMI_RESPONSE && msg_id == 0x004du && !cbd_error(sdu, size)) ||
                    (sdu[0] == CBQ_QMI_INDICATION && msg_id == 0x004eu))) {
    const uint8_t ns_t = (msg_id == 0x004du) ? 0x4au : 0x4cu;
    const uint8_t ni_t = (msg_id == 0x004du) ? 0x4bu : 0x4du;
    uint32_t ls_len = 0, ns_len = 0, li_len = 0, ni_len = 0;
    const uint8_t *ls = cbd_find(sdu, size, 0x14u, &ls_len);
    const uint8_t *ns = cbd_find(sdu, size, ns_t, &ns_len);
    const uint8_t *li = cbd_find(sdu, size, 0x19u, &li_len);
    const uint8_t *ni = cbd_find(sdu, size, ni_t, &ni_len);
    const int lte_srv = (ls && ls_len == 3u) ? int(ls[0]) : -1;
    const int nr_srv = (ns && ns_len == 3u) ? int(ns[0]) : -1;
    const int lte_dom = (li && li_len >= 2u && li[0] == 1u) ? int(li[1]) : -1;
    const int nr_dom = (ni && ni_len >= 2u && ni[0] == 1u) ? int(ni[1]) : -1;
    const int lte_roam = (li && li_len >= 6u && li[4] == 1u) ? int(li[5]) : -1;
    const int nr_roam = (ni && ni_len >= 6u && ni[4] == 1u) ? int(ni[5]) : -1;
    static uint16_t last_sm;
    static int last_ls = -2, last_ns = -2, last_ld = -2, last_nd = -2, last_lr = -2, last_nr_r = -2;
    static unsigned sys_seen;
    if ((msg_id != last_sm || lte_srv != last_ls || nr_srv != last_ns || lte_dom != last_ld ||
         nr_dom != last_nd || lte_roam != last_lr || nr_roam != last_nr_r) && sys_seen < 16u) {
      last_sm = msg_id; last_ls = lte_srv; last_ns = nr_srv; last_ld = lte_dom; last_nd = nr_dom;
      last_lr = lte_roam; last_nr_r = nr_roam;
      ++sys_seen;
      printf("ZORN NAS sys: msg=0x%x lte_srv=%d nr_srv=%d lte_dom=%d nr_dom=%d lte_roam=%d nr_roam=%d\n",
             msg_id, lte_srv, nr_srv, lte_dom, nr_dom, lte_roam, nr_roam);
    }
  }
  // Call after pushing host frames because bb_nas_emit_ims_pref_ind reuses bb_out.
  const uint8_t *obs = sdu;
  if (promote && size <= sizeof bb_fix) {
    memcpy(bb_fix, sdu, size);
    zorn_nas_promote_nr_domain(bb_fix, size, sub);
    xigua_nas_ims_pref_promote_nr_vops(bb_fix, size);
    obs = bb_fix;
  }
  if (xigua_nas_ims_pref_observe_sysinfo(&bb_ims_pref, obs, size))
    bb_nas_emit_ims_pref_ind();
  uint16_t mcc = 0, mnc = 0;
  uint8_t pcs = 0;
  if (qcom_nas_extract_plmn(obs, size, &mcc, &mnc, &pcs))
    bb_nas_query_plmn(mcc, mnc, pcs);
}

""",
    )
    replace_once(
        '  if (bb_nas_ims_host_request(r, sdu)) return;\n',
        '  if (r.service == CBD_SVC_WDA && r.len >= CBQ_SDU_HDR) {\n'
        '    static unsigned wda_seen;\n'
        '    if (__atomic_fetch_add(&wda_seen, 1, __ATOMIC_RELAXED) < 16) {\n'
        '      printf("ZORN WDA host req: cid=%u msg=0x%x len=%u allowed=%d\\n",\n'
        '             r.cid, cbd_rd16(sdu + 3), r.len, cbd_board_request_allowed(r.service, sdu, r.len));\n'
        '    }\n'
        '  }\n'
        '  if (bb_nas_ims_host_request(r, sdu)) return;\n'
        '  if (bb_nas_mux_host_to_modem(r, sdu)) return;\n',
    )
    replace_once(
        '    if (bb_ch[fChannel].owner == this) bb_ch[fChannel].owner = nullptr;\n',
        r"""    if (bb_ch[fChannel].owner == this) {
      bb_ch[fChannel].owner = nullptr;
      if (fChannel == CBH_QMUX1 || fChannel == CBH_QMUX2) {
        const uint8_t qmux = (fChannel == CBH_QMUX1) ? 0u : 1u;
        for (uint32_t i = 0; i < CBQ_MAX_CLIENTS; ++i) {
          if (bb_qmux.client[i].used && bb_qmux.client[i].channel == qmux) {
            const bool is_nas = bb_qmux.client[i].service == CBD_SVC_NAS;
            cbq_client_free(&bb_qmux, i);
            if (is_nas) bb_qmux.client[i].release_pending = 0;
          }
        }
        for (int i = 0; i < 128; ++i) {
          if (bb_nas_relays[i].used && bb_nas_relays[i].host_channel == qmux)
            bb_nas_relays[i].used = 0;
        }
      }
    }
""",
    )
    replace_once(
        '      return bb_pdp_block(static_cast<uint32_t>(args->scalarInput[0]), static_cast<uint32_t>(args->scalarInput[1]));\n',
        '      static unsigned sel16_seen;\n'
        '      if (__atomic_fetch_add(&sel16_seen, 1, __ATOMIC_RELAXED) < 32)\n'
        '        printf("ZORN pdp: selector 16 unit=%u blocked=%u\\n",\n'
        '               static_cast<uint32_t>(args->scalarInput[0]), static_cast<uint32_t>(args->scalarInput[1]));\n'
        '      return bb_pdp_block(static_cast<uint32_t>(args->scalarInput[0]), static_cast<uint32_t>(args->scalarInput[1]));\n',
    )
    replace_once(
        '    } else if (bb_plmn_slot >= 0 && dst_port == CBQ_PORT_BASE + (uint32_t)bb_plmn_slot) {\n'
        '      bb_nas_handle_plmn_resp(static_cast<const uint8_t *>(body), size);\n',
        '    } else if (bb_telephony_reference_reply(r, static_cast<const uint8_t *>(body), size)) {\n'
        '    } else if (bb_plmn_slot >= 0 && dst_port == CBQ_PORT_BASE + (uint32_t)bb_plmn_slot) {\n'
        '      bb_nas_handle_plmn_resp(static_cast<const uint8_t *>(body), size);\n'
        '    } else if (bb_nas_mux_slot[0] >= 0 && dst_port == CBQ_PORT_BASE + (uint32_t)bb_nas_mux_slot[0]) {\n'
        '      bb_nas_mux_modem_to_host(0, static_cast<const uint8_t *>(body), size);\n'
        '    } else if (bb_nas_mux_slot[1] >= 0 && dst_port == CBQ_PORT_BASE + (uint32_t)bb_nas_mux_slot[1]) {\n'
        '      bb_nas_mux_modem_to_host(1, static_cast<const uint8_t *>(body), size);\n',
    )
    # Telephony reference read-only probe + QMI_VOICE (0x09) 0x2e VoLTE/VoNR rewrite + AppleH6CamIn sentinel.
    # Ported from UniXNU/drivers/QcomSdx70Baseband/wds-bridge/baseband/CommCenterTelephonyReference.inc.
    insert(
        'static void bb_init(void)\n',
        r"""extern "C" void zorn_audio_modem_call_list(const uint32_t *entries, uint32_t count) __attribute__((weak_import));
static unsigned zorn_stage;
static uint64_t zorn_ctl_sel_mask;
static uint32_t zorn_ctl_last_sel;
static uint32_t zorn_ctl_pwr_on;
static uint32_t zorn_ctl_pwr_off;
static uint32_t zorn_ctl_resets;
static uint32_t zorn_abp_alive_at;
static uint8_t zorn_abp_drop_pending;
static void bb_queue_tx(uint32_t local_port, uint32_t node, uint32_t port, const uint8_t *data, uint32_t len);

enum ZornTelReply {
  ZTelBindSub, ZTelReadReg, ZTelReadServices, ZTelReadEnabled, ZTelReadSmsReady, ZTelReadSmsCenter
};
struct ZornTelQuery {
  unsigned service;
  uint16_t message;
  ZornTelReply reply;
  uint8_t subscription;
};
static constexpr ZornTelQuery kZornTelQueries[] = {
  { 0x21u, 0x33u, ZTelBindSub,       0u },
  { 0x21u, 0x20u, ZTelReadReg,       0u },
  { 0x21u, 0x21u, ZTelReadServices,  0u },
  { 0x12u, 0x98u, ZTelBindSub,       0u },
  { 0x12u, 0x90u, ZTelReadEnabled,   0u },
  { 0x05u, 0x4cu, ZTelBindSub,       0u },
  { 0x05u, 0x5cu, ZTelReadSmsReady,  0u },
  { 0x05u, 0x34u, ZTelReadSmsCenter, 0u },
};
static constexpr unsigned kZornTelQueryCount = sizeof kZornTelQueries / sizeof *kZornTelQueries;

struct ZornTelProbe {
  unsigned next, extra_scans;
  uint16_t transaction;
  int slot;
  unsigned node, port, start_at, deadline;
  bool pending;
};
static ZornTelProbe bb_tel_probe = { 0u, 0u, 0x8d00u, -1, 0u, 0u, 0u, 0u, false };

static void bb_tel_advance(bool skip_sub)
{
  auto &p = bb_tel_probe;
  if (skip_sub) {
    do { ++p.next; }
    while (p.next < kZornTelQueryCount && kZornTelQueries[p.next].reply != ZTelBindSub);
  } else {
    ++p.next;
  }
  if (p.slot >= 0 && (p.next == kZornTelQueryCount || kZornTelQueries[p.next].reply == ZTelBindSub)) {
    cbq_client_free(&bb_qmux, unsigned(p.slot));
    p.slot = -1;
  }
  p.pending = false;
}

static int bb_tel_field(const uint8_t *sdu, uint32_t len, unsigned type, unsigned width)
{
  uint32_t bytes = 0;
  const uint8_t *value = cbd_find(sdu, len, type, &bytes);
  if (!value || bytes != width) return -1;
  return (width == 1u) ? int(value[0]) : int(cbd_rd32(value));
}

static bool bb_telephony_reference_reply(const cbq_result &r, const uint8_t *sdu, uint32_t len)
{
  auto &p = bb_tel_probe;
  if (!p.pending || p.slot < 0 || r.local_port != CBQ_PORT_BASE + unsigned(p.slot)) return false;
  const auto &q = kZornTelQueries[p.next];
  if (len < 14u || sdu[0] != CBQ_QMI_RESPONSE || cbd_rd16(sdu + 1) != p.transaction ||
      cbd_rd16(sdu + 3) != q.message || cbd_rd16(sdu + 5) != len - 7u || !cbd_sdu_ok(sdu, len))
    return true;
  const unsigned error = cbd_error(sdu, len);
  const bool skip = (q.reply == ZTelBindSub && error != 0u);
  switch (q.reply) {
  case ZTelBindSub:
    printf("ZORN telephony read: bind service=0x%x sub=%u error=%u\n", q.service, q.subscription, error);
    break;
  case ZTelReadReg:
    printf("ZORN telephony read: IMSA sub=%u error=%u registration=%d technology=%d\n",
           q.subscription, error, bb_tel_field(sdu, len, 0x12u, 4u), bb_tel_field(sdu, len, 0x14u, 4u));
    break;
  case ZTelReadServices:
    printf("ZORN telephony read: IMSA sub=%u error=%u sms=%d voice=%d\n",
           q.subscription, error, bb_tel_field(sdu, len, 0x10u, 4u), bb_tel_field(sdu, len, 0x11u, 4u));
    break;
  case ZTelReadEnabled:
    printf("ZORN telephony read: IMSS sub=%u error=%u voice=%d registration=%d sms=%d\n",
           q.subscription, error, bb_tel_field(sdu, len, 0x11u, 1u),
           bb_tel_field(sdu, len, 0x19u, 1u), bb_tel_field(sdu, len, 0x1bu, 1u));
    break;
  case ZTelReadSmsReady:
    printf("ZORN telephony read: WMS sub=%u error=%u ready=%d\n",
           q.subscription, error, bb_tel_field(sdu, len, 0x11u, 4u));
    break;
  case ZTelReadSmsCenter:
    printf("ZORN telephony read: WMS SMSC sub=%u error=%u\n", q.subscription, error);
    break;
  }
  bb_tel_advance(skip);
  return true;
}

static void bb_telephony_reference_poll(void)
{
  if (!bb_lock || !bb_published) return;
  uint32_t tx_port = 0, tx_node = 0, tx_dst = 0, tx_len = 0;
  uint8_t request[14];
  IOLockLock(bb_lock);
  auto &p = bb_tel_probe;
  if (p.next == kZornTelQueryCount) {
    if (p.extra_scans >= 2u) { IOLockUnlock(bb_lock); return; }
    ++p.extra_scans;
    p.next = 0u;
    p.start_at = bb_now_ms() + 45000u;
  }
  const unsigned now = bb_now_ms();
  if (!p.start_at) {
    if (zorn_stage != 3u) { IOLockUnlock(bb_lock); return; }
    p.start_at = now + 12000u;
  }
  if (int32_t(now - p.start_at) < 0) { IOLockUnlock(bb_lock); return; }
  const auto &q = kZornTelQueries[p.next];
  if (p.pending) {
    if (int32_t(now - p.deadline) >= 0) {
      printf("ZORN telephony read: timeout service=0x%x msg=0x%x\n", q.service, q.message);
      bb_tel_advance(true);
    }
    IOLockUnlock(bb_lock);
    return;
  }
  const struct cbq_server *peer = cbq_server_find(&bb_qmux, q.service);
  if (!peer || (p.slot >= 0 && (p.node != peer->node || p.port != peer->port))) {
    printf("ZORN telephony read: QRTR peer unavailable service=0x%x\n", q.service);
    bb_tel_advance(true);
    IOLockUnlock(bb_lock);
    return;
  }
  if (p.slot < 0) {
    p.slot = cbq_client_alloc(&bb_qmux, CBQ_INTERNAL, q.service);
    if (p.slot < 0) { p.next = kZornTelQueryCount; IOLockUnlock(bb_lock); return; }
    p.node = peer->node;
    p.port = peer->port;
  }
  const unsigned payload = (q.reply != ZTelBindSub) ? 0u : (q.service == 5u ? 1u : 4u);
  const uint8_t tlv_type = (q.service == 0x21u) ? 0x10u : 0x01u;
  memset(request, 0, sizeof request);
  request[0] = CBQ_QMI_REQUEST;
  cbd_wr16(request + 1, ++p.transaction);
  cbd_wr16(request + 3, q.message);
  cbd_wr16(request + 5, payload ? uint16_t(3u + payload) : 0u);
  if (payload) {
    request[7] = tlv_type;
    cbd_wr16(request + 8, uint16_t(payload));
    request[10] = q.subscription;
  }
  tx_port = CBQ_PORT_BASE + unsigned(p.slot);
  tx_node = p.node;
  tx_dst = p.port;
  tx_len = payload ? (10u + payload) : 7u;
  p.pending = true;
  p.deadline = now + 4000u;
  bb_queue_tx(tx_port, tx_node, tx_dst, request, tx_len);
  IOLockUnlock(bb_lock);
}

enum ZornVoiceBindState : uint8_t { ZVB_Unbound = 0, ZVB_Pending = 1, ZVB_Confirmed = 2 };
struct ZornVoiceBinding {
  uint32_t node, port, deadline_ms;
  uint16_t transaction;
  uint8_t sub;
  ZornVoiceBindState state;
};
static ZornVoiceBinding bb_voice_bindings[CBQ_MAX_CLIENTS];
static uint32_t bb_voice_sub_calls[2][16 * 3];
static unsigned bb_voice_sub_count[2];

static ZornVoiceBinding *bb_voice_binding(uint32_t local_port, uint8_t channel, uint8_t service)
{
  const unsigned slot = local_port - CBQ_PORT_BASE;
  return (service == 9u && channel != CBQ_INTERNAL && slot < CBQ_MAX_CLIENTS)
      ? &bb_voice_bindings[slot] : nullptr;
}

static void bb_voice_bind_sent(const cbq_result &r, const uint8_t *sdu)
{
  if (r.service != 9u || r.len < CBQ_SDU_HDR) return;
  const uint16_t msg = cbd_rd16(sdu + 3);
  if (msg == 0x0020u || msg == 0x0021u || msg == 0x0022u) {
    static unsigned voice_req_seen;
    if (__atomic_fetch_add(&voice_req_seen, 1, __ATOMIC_RELAXED) < 32u)
      printf("ZORN VOICE req: cid=%u msg=0x%x len=%u\n", r.cid, msg, r.len);
  }
  auto *b = bb_voice_binding(r.local_port, r.channel, r.service);
  if (!b || msg != 0x0044u) return;
  memset(b, 0, sizeof *b);
  if (r.len == 11u && sdu[7] == 1u && cbd_rd16(sdu + 8) == 1u && sdu[10] <= 1u) {
    *b = { r.node, r.port, bb_now_ms() + 2000u, cbd_rd16(sdu + 1), sdu[10], ZVB_Pending };
  }
}

static void bb_voice_peer_removed(uint32_t node, uint32_t port)
{
  bool confirmed = false;
  for (auto &b : bb_voice_bindings) {
    if (b.node == node && b.port == port) {
      confirmed = confirmed || b.state == ZVB_Confirmed;
      memset(&b, 0, sizeof b);
    }
  }
  if (confirmed) {
    bb_voice_sub_count[0] = bb_voice_sub_count[1] = 0u;
    if (zorn_audio_modem_call_list) zorn_audio_modem_call_list(nullptr, 0u);
  }
}

static void bb_voice_status_reply(const cbq_result &r, uint32_t dst_port, uint32_t node, uint32_t port,
                                  uint8_t *sdu, uint32_t size)
{
  if (r.service != 9u || size < CBQ_SDU_HDR || cbd_rd16(sdu + 5) != size - CBQ_SDU_HDR || !cbd_sdu_ok(sdu, size))
    return;
  const unsigned message = cbd_rd16(sdu + 3);
  if (sdu[0] == CBQ_QMI_RESPONSE && (message == 0x0020u || message == 0x0021u || message == 0x0022u)) {
    static unsigned voice_rsp_seen;
    if (__atomic_fetch_add(&voice_rsp_seen, 1, __ATOMIC_RELAXED) < 32u) {
      uint32_t cbytes = 0;
      const uint8_t *cid = cbd_find(sdu, size, 0x10u, &cbytes);
      printf("ZORN VOICE rsp: cid=%u msg=0x%x err=%u call=%d\n",
             r.cid, message, cbd_error(sdu, size), (cid && cbytes == 1u) ? int(cid[0]) : -1);
    }
  }
  auto *b = bb_voice_binding(dst_port, r.channel, r.service);
  if (!b || b->state == ZVB_Unbound || b->node != node || (port && b->port != port)) return;
  if (sdu[0] == CBQ_QMI_RESPONSE && message == 0x0044u) {
    if (b->state == ZVB_Pending && cbd_rd16(sdu + 1) == b->transaction) {
      const bool ok = int32_t(bb_now_ms() - b->deadline_ms) < 0 && !cbd_error(sdu, size);
      b->state = ok ? ZVB_Confirmed : ZVB_Unbound;
      if (ok) {
        static unsigned voice_bind_seen;
        if (__atomic_fetch_add(&voice_bind_seen, 1, __ATOMIC_RELAXED) < 16u)
          printf("ZORN VOICE bind confirmed: cid=%u sub=%u\n", r.cid, b->sub);
      }
    }
    return;
  }
  if (b->state != ZVB_Confirmed || sdu[0] != CBQ_QMI_INDICATION || message != 0x002eu) return;
  unsigned bytes = 0;
  uint8_t *calls = const_cast<uint8_t *>(cbd_find(sdu, size, 1u, &bytes));
  if (!calls || !bytes || calls[0] > 16u || bytes != 1u + 7u * calls[0]) return;
  if (zorn_audio_modem_call_list) {
    const unsigned sub = b->sub < 2u ? b->sub : 0u;
    unsigned count = 0u;
    for (unsigned i = 0; i < calls[0]; ++i) {
      const uint8_t *call = calls + 1u + 7u * i;
      if (call[1] == 2u || call[1] == 3u || call[1] == 5u) {
        static unsigned raw_reports;
        if (__atomic_fetch_add(&raw_reports, 1, __ATOMIC_RELAXED) < 32u)
          printf("ZORN VOICE raw: sub=%u call=%u state=%u type=%u dir=%u mode=%u\n",
                 b->sub, call[0], call[1], call[2], call[3], call[4]);
      }
      if (call[2] != 0u && call[2] != 2u) continue;
      bb_voice_sub_calls[sub][count * 3u]      = call[0] | (sub << 8);
      bb_voice_sub_calls[sub][count * 3u + 1u] = call[1];
      bb_voice_sub_calls[sub][count * 3u + 2u] = call[3];
      ++count;
    }
    bb_voice_sub_count[sub] = count;
    uint32_t merged[16 * 3];
    memset(merged, 0, sizeof merged);
    unsigned total = 0u;
    for (unsigned s = 0; s < 2u && total < 16u; ++s) {
      for (unsigned i = 0; i < bb_voice_sub_count[s] && total < 16u; ++i) {
        merged[total * 3u]      = bb_voice_sub_calls[s][i * 3u];
        merged[total * 3u + 1u] = bb_voice_sub_calls[s][i * 3u + 1u];
        merged[total * 3u + 2u] = bb_voice_sub_calls[s][i * 3u + 2u];
        ++total;
      }
    }
    zorn_audio_modem_call_list(merged, total);
  }
  for (unsigned i = 0; i < calls[0]; ++i) {
    uint8_t *call = calls + 1u + 7u * i;
    if (call[2] != 2u || (call[4] != 4u && call[4] != 8u)) continue;
    const unsigned mode = call[4];
    call[2] = 0u;
    call[4] = 2u;
    static unsigned reports;
    if (__atomic_fetch_add(&reports, 1, __ATOMIC_RELAXED) < 48u)
      printf("ZORN VOICE call: sub=%u call=%u state=%u mode=%u->2 type=2->0\n",
             b->sub, call[0], call[1], mode);
  }
}

class AppleH6CamIn : public IOService {
  OSDeclareDefaultStructors(AppleH6CamIn)
};
OSDefineMetaClassAndStructors(AppleH6CamIn, IOService)

""",
    )
    replace_once(
        '  bb_sim_request(r, sdu);\n',
        '  bb_voice_bind_sent(r, sdu);\n'
        '  bb_sim_request(r, sdu);\n',
    )
    replace_once(
        '  if (service == CBD_SVC_WDS) bzero(bb_pdp_clients, sizeof bb_pdp_clients);\n',
        '  if (service == CBD_SVC_WDS) bzero(bb_pdp_clients, sizeof bb_pdp_clients);\n'
        '  if (service == 9u) bb_voice_peer_removed(node, port);\n',
    )
    replace_once(
        '  if (r.service == CBD_SVC_WDS) bb_pdp_note(dst_port, r.cid, r.channel, static_cast<const uint8_t *>(body), size);\n',
        '  if (r.service == CBD_SVC_WDS) bb_pdp_note(dst_port, r.cid, r.channel, static_cast<const uint8_t *>(body), size);\n'
        '  if (r.service == 9u && size + CBQ_HDR <= sizeof bb_out)\n'
        '    bb_voice_status_reply(r, dst_port, src_node, 0u, bb_out + CBQ_HDR, size);\n',
    )
    replace_once(
        '  bb_pdp_poll();\n',
        '  bb_pdp_poll();\n'
        '  bb_telephony_reference_poll();\n',
    )
    replace_once(
        '  made += provider && bb_publish<AppleIPAppender>(provider);\n',
        '  made += provider && bb_publish<AppleIPAppender>(provider);\n',
    )
    replace_once(
        'class AppleH6CamIn : public IOService {\n'
        '  OSDeclareDefaultStructors(AppleH6CamIn)\n'
        '};\n'
        'OSDefineMetaClassAndStructors(AppleH6CamIn, IOService)\n\n',
        '',
    )
    replace_once(
        '    const int result = cbc_call(&bb_control, selector, args->scalarInput, args->scalarInputCount, out, &nout);\n'
        '    // A reset or power-on goes back to before SendImage: nothing greets until the next one.\n'
        '    if (!result && (selector == CBC_RESET_MODEM || selector == CBC_POWERCYCLE || (selector == CBC_POWER && args->scalarInputCount && args->scalarInput[0]))) {\n'
        '      bb_boot_image_sent = false;\n'
        '      bb_flush(CBH_SAHARA);\n'
        '    }\n'
        '    IOLockUnlock(bb_lock);\n'
        '    if (result == CBC_UNSUPPORTED) printf("COACHZ baseband: AppleBaseband selector %u unsupported\\n", selector);\n',
        '    const uint8_t was_powered = bb_control.powered;\n'
        '    const int result = cbc_call(&bb_control, selector, args->scalarInput, args->scalarInputCount, out, &nout);\n'
        '    zorn_ctl_last_sel = selector;\n'
        '    if (selector < 64u) zorn_ctl_sel_mask |= (1ull << selector);\n'
        '    if (!result && selector == CBC_POWER) {\n'
        '      if (bb_control.powered) {\n'
        '        zorn_ctl_pwr_on++;\n'
        '        zorn_abp_drop_pending = 1;\n'
        '        zorn_abp_alive_at = bb_now_ms() + 100u;\n'
        '      } else {\n'
        '        zorn_ctl_pwr_off++;\n'
        '        zorn_abp_drop_pending = 1;\n'
        '        zorn_abp_alive_at = 0;\n'
        '      }\n'
        '    }\n'
        '    if (!result && (selector == CBC_RESET_MODEM || selector == CBC_POWERCYCLE)) {\n'
        '      zorn_ctl_resets++;\n'
        '      zorn_abp_drop_pending = 1;\n'
        '      zorn_abp_alive_at = bb_now_ms() + 100u;\n'
        '    }\n'
        '    // A reset or power-on goes back to before SendImage: nothing greets until the next one.\n'
        '    if (!result && (selector == CBC_RESET_MODEM || selector == CBC_POWERCYCLE || (selector == CBC_POWER && args->scalarInputCount && args->scalarInput[0]))) {\n'
        '      bb_boot_image_sent = false;\n'
        '      bb_flush(CBH_SAHARA);\n'
        '    }\n'
        '    IOLockUnlock(bb_lock);\n'
        '    static unsigned zorn_bb_log;\n'
        '    if (__atomic_fetch_add(&zorn_bb_log, 1u, __ATOMIC_RELAXED) < 32u) {\n'
        '      printf("COACHZ baseband: AppleBaseband sel=%u in=%u(%llu) out=%u(%llu) rc=0x%x\\n",\n'
        '             selector, args->scalarInputCount,\n'
        '             args->scalarInputCount ? (unsigned long long)args->scalarInput[0] : 0ull,\n'
        '             nout, nout ? (unsigned long long)out[0] : 0ull, unsigned(result));\n'
        '    }\n'
        '    if (result == CBC_UNSUPPORTED) printf("COACHZ baseband: AppleBaseband selector %u unsupported\\n", selector);\n',
    )
    replace_once(
        '  bb_pdp_poll();\n'
        '  bb_telephony_reference_poll();\n',
        '  uint8_t drop_now = 0;\n'
        '  uint8_t alive_now = 0;\n'
        '  IOLockLock(bb_lock);\n'
        '  if (zorn_abp_drop_pending) {\n'
        '    zorn_abp_drop_pending = 0;\n'
        '    drop_now = 1;\n'
        '  } else if (zorn_abp_alive_at && int32_t(bb_now_ms() - zorn_abp_alive_at) >= 0) {\n'
        '    zorn_abp_alive_at = 0;\n'
        '    alive_now = 1;\n'
        '  }\n'
        '  IOLockUnlock(bb_lock);\n'
        '  if (drop_now) zorn_baseband_bootstage(0);\n'
        '  else if (alive_now) zorn_baseband_bootstage(3);\n'
        '  bb_pdp_poll();\n'
        '  bb_telephony_reference_poll();\n',
    )
    replace_once(
        '  printf("COACHZ qmi: %u s: %u trace lines, %u held back by the budget\\n", second, bb_trace_lines, bb_trace_held);\n',
        '  printf("COACHZ baseband: %u s: bootstage %u powered %u ctl_mask 0x%llx (pwr %u/%u rst %u last %u)\\n",\n'
        '         second, zorn_stage, unsigned(bb_control.powered),\n'
        '         (unsigned long long)zorn_ctl_sel_mask, zorn_ctl_pwr_on, zorn_ctl_pwr_off,\n'
        '         zorn_ctl_resets, zorn_ctl_last_sel);\n'
        '  printf("COACHZ qmi: %u s: %u trace lines, %u held back by the budget\\n", second, bb_trace_lines, bb_trace_held);\n',
    )
    replace_once(
        '        for (int i = 0; i < 128; ++i) {\n'
        '          if (bb_nas_relays[i].used && bb_nas_relays[i].host_channel == qmux)\n'
        '            bb_nas_relays[i].used = 0;\n'
        '        }\n',
        '        for (int i = 0; i < 128; ++i) {\n'
        '          if (bb_nas_relays[i].used && bb_nas_relays[i].host_channel == qmux)\n'
        '            bb_nas_relays[i].used = 0;\n'
        '        }\n'
        '        for (uint32_t i = 0; i < CBQ_MAX_CLIENTS; ++i) {\n'
        '          if (!bb_qmux.client[i].used) memset(&bb_voice_bindings[i], 0, sizeof bb_voice_bindings[i]);\n'
        '        }\n',
    )
    replace_once(
        'extern "C" int coachz_baseband_qrtr(uint32_t dst_port, uint32_t src_node, uint32_t, const void *body, uint32_t size)\n',
        'extern "C" int coachz_baseband_qrtr(uint32_t dst_port, uint32_t src_node, uint32_t src_port, const void *body, uint32_t size)\n',
    )
    replace_once(
        '    bb_voice_status_reply(r, dst_port, src_node, 0u, bb_out + CBQ_HDR, size);\n',
        '    bb_voice_status_reply(r, dst_port, src_node, src_port, bb_out + CBQ_HDR, size);\n',
    )
    # V57AP (iOS 27) IOKit class/property alignment ported from UniXNU/drivers/QcomSdx70Baseband (fcf3bb6, 4a9a8fe).
    replace_once(
        '  bool setup(uint32_t channel)\n'
        '  {\n'
        '    fChannel = channel;\n'
        '    return setProperty(CBH_PROTOCOL_KEY, cbh_published[channel]);\n'
        '  }\n',
        '  bool setup(uint32_t channel)\n'
        '  {\n'
        '    fChannel = channel;\n'
        '    setProperty("ABPInterfaceUnit", 0ull, 32);\n'
        '    setProperty("IOUserClientClass", "AppleBasebandPCIUserClient");\n'
        '    return setProperty(CBH_PROTOCOL_KEY, cbh_published[channel]);\n'
        '  }\n',
    )
    replace_once(
        'OSDefineMetaClassAndStructors(AppleBasebandPCIInterface, IOService)\n',
        'OSDefineMetaClassAndStructors(AppleBasebandPCIInterface, IOService)\n\n'
        'class AppleBasebandPCIBHIInterface : public AppleBasebandPCIInterface {\n'
        '  OSDeclareDefaultStructors(AppleBasebandPCIBHIInterface)\n'
        '};\n'
        'OSDefineMetaClassAndStructors(AppleBasebandPCIBHIInterface, AppleBasebandPCIInterface)\n\n'
        'class AppleBasebandPCIMHIInterface : public AppleBasebandPCIInterface {\n'
        '  OSDeclareDefaultStructors(AppleBasebandPCIMHIInterface)\n'
        '};\n'
        'OSDefineMetaClassAndStructors(AppleBasebandPCIMHIInterface, AppleBasebandPCIInterface)\n',
    )
    replace_once(
        'OSDefineMetaClassAndStructors(AppleBasebandPCIControl, IOService)\n',
        'OSDefineMetaClassAndStructors(AppleBasebandPCIControl, IOService)\n\n'
        'class AppleBasebandPCIMAVControl : public AppleBasebandPCIControl {\n'
        '  OSDeclareDefaultStructors(AppleBasebandPCIMAVControl)\n'
        'public:\n'
        '  IOReturn newUserClient(task_t t, void *s, UInt32 type, OSDictionary *p, IOUserClient **out) override\n'
        '  {\n'
        '    static uint32_t seen;\n'
        '    if (!__atomic_exchange_n(&seen, 1, __ATOMIC_RELAXED))\n'
        '      printf("COACHZ baseband: first user client on AppleBasebandPCIMAVControl\\n");\n'
        '    return AppleBasebandPCIControl::newUserClient(t, s, type, p, out);\n'
        '  }\n'
        '  IOReturn newUserClient(task_t t, void *s, UInt32 type, IOUserClient **out) override { return newUserClient(t, s, type, nullptr, out); }\n'
        '};\n'
        'OSDefineMetaClassAndStructors(AppleBasebandPCIMAVControl, AppleBasebandPCIControl)\n',
    )
    replace_once(
        'class AppleBaseband : public IOService {\n'
        '  OSDeclareDefaultStructors(AppleBaseband)\n'
        'public:\n'
        '  IOReturn newUserClient(task_t t, void *s, UInt32 type, OSDictionary *p, IOUserClient **out) override\n'
        '  {\n'
        '    return bb_open<AppleBasebandUserClient>(this, t, s, type, p, out);\n'
        '  }\n',
        'class AppleBaseband : public IOService {\n'
        '  OSDeclareDefaultStructors(AppleBaseband)\n'
        'public:\n'
        '  bool start(IOService *provider) override\n'
        '  {\n'
        '    if (!IOService::start(provider)) return false;\n'
        '    setProperty("BasebandChipID", uint64_t(CBS_CHIP_ID), 32);\n'
        '    setProperty("BasebandRadioType", "Mav25");\n'
        '    setProperty("PCIDriverIsUp", kOSBooleanTrue);\n'
        '    return true;\n'
        '  }\n'
        '  IOReturn newUserClient(task_t t, void *s, UInt32 type, OSDictionary *p, IOUserClient **out) override\n'
        '  {\n'
        '    static uint32_t seen;\n'
        '    if (!__atomic_exchange_n(&seen, 1, __ATOMIC_RELAXED))\n'
        '      printf("COACHZ baseband: first user client on AppleBaseband\\n");\n'
        '    return bb_open<AppleBasebandUserClient>(this, t, s, type, p, out);\n'
        '  }\n',
    )
    replace_once(
        'class AppleIPAppender : public IOService {\n'
        '  OSDeclareDefaultStructors(AppleIPAppender)\n'
        'public:\n'
        '  IOReturn newUserClient(task_t t, void *s, UInt32 type, OSDictionary *p, IOUserClient **out) override\n'
        '  {\n'
        '    return bb_open<AppleIPAppenderUserClient>(this, t, s, type, p, out);\n'
        '  }\n',
        'class AppleIPAppender : public IOService {\n'
        '  OSDeclareDefaultStructors(AppleIPAppender)\n'
        'public:\n'
        '  IOReturn newUserClient(task_t t, void *s, UInt32 type, OSDictionary *p, IOUserClient **out) override\n'
        '  {\n'
        '    static uint32_t seen;\n'
        '    if (!__atomic_exchange_n(&seen, 1, __ATOMIC_RELAXED))\n'
        '      printf("COACHZ baseband: first user client on AppleIPAppender\\n");\n'
        '    return bb_open<AppleIPAppenderUserClient>(this, t, s, type, p, out);\n'
        '  }\n',
    )
    replace_once(
        '  made += provider && bb_publish<AppleBaseband>(provider);\n'
        '  made += provider && bb_publish<AppleBasebandPCIControl>(provider);\n'
        '  for (uint32_t c = 0; c < CBH_PUBLISHED; c++) made += provider && bb_publish<AppleBasebandPCIInterface>(provider, c);\n',
        '  if (provider) {\n'
        '    IORegistryEntry *dtEntry = IORegistryEntry::fromPath("/baseband", gIODTPlane);\n'
        '    IOService *dtProvider = OSDynamicCast(IOService, dtEntry);\n'
        '    IOService *bbService = dtProvider ? bb_publish<AppleBaseband>(dtProvider) : nullptr;\n'
        '    bool attachedDt = bbService != nullptr;\n'
        '    if (!bbService) bbService = bb_publish<AppleBaseband>(provider);\n'
        '    printf("COACHZ baseband: AppleBaseband attached=%s\\n", attachedDt ? "/baseband" : "IOResources");\n'
        '    OSSafeReleaseNULL(dtEntry);\n'
        '    made += bbService != nullptr;\n'
        '  }\n'
        '  made += provider && bb_publish<AppleBasebandPCIMAVControl>(provider);\n'
        '  for (uint32_t c = 0; c < CBH_PUBLISHED; c++) {\n'
        '    if (!provider) continue;\n'
        '    if (c == CBH_PBL || c == CBH_SAHARA) made += bb_publish<AppleBasebandPCIBHIInterface>(provider, c) != nullptr;\n'
        '    else made += bb_publish<AppleBasebandPCIMHIInterface>(provider, c) != nullptr;\n'
        '  }\n',
    )
    return text
