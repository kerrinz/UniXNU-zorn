// SPDX-License-Identifier: BSD-2-Clause-Patent
// pineapple.dtsi qcom,health_monitor and Xiaomi system_health_monitor_v01.
// A single read-only health check after registration. No SSR or timer action.
constexpr uint32_t healthPort = 0x4006;

void healthRequest(void *ctx, QcomQrtr *router, uint32_t port, uint32_t node,
                   uint32_t from, const uint8_t *data, uint32_t size) {
    auto &l = *static_cast<Link *>(ctx);
    QcomQmiMessage m = {};
    if (!l.storage || !router->hello_received || node != router->remote_node ||
        !from || from == QCOM_QRTR_PORT_CTRL || l.pending == kDepth ||
        qcom_qmi_parse(data,size,&m) || m.type != QCOM_QMI_REQUEST ||
        m.length + QCOM_QMI_HEADER != size) return;
    uint32_t n = 0;
    const auto *value = qcom_qmi_tlv(&m,0x10,&n);
    bool valid = false;
    if (m.message == 0x20) {
        uint32_t bytes = 0;
        const auto *timeout = qcom_qmi_tlv(&m,0x11,&bytes);
        constexpr const char *names[] = {"msm_mpss"};
        valid = (n == 8 || n == 9) && routeClass(value,n,names) == 1 &&
                (!timeout || bytes == 4) && m.length == n + 3 + (timeout ? 7 : 0);
    } else if (m.message == 0x22) {
        valid = from == l.healthPeer && l.healthSent && !l.healthDone &&
                value && n == 4 && m.length == 7 && word(value) <= 1;
    } else return;
    const uint8_t receipt[] = {QCOM_QMI_RESPONSE,data[1],data[2],data[3],data[4],
                               7,0,2,4,0,uint8_t(!valid),0,uint8_t(valid ? 0 : 41),0};
    if (qcom_qrtr_send_data(router,port,node,from,receipt,sizeof receipt) || !valid) return;
    if (m.message == 0x20) {
        if (!l.healthSent) l.healthPeer = from;
        ++l.healthRegistrations;
    } else {
        l.healthDone = true;
        mpssLog("K80 MPSS health result=%u\n",word(value));
    }
}

void checkHealth(Link &l) {
    if (!l.healthPeer || l.healthSent || l.healthQueued || l.stopping || l.pending ||
        !l.fileRouter.hello_received) return;
    if (!++l.transaction) ++l.transaction;
    const uint8_t check[] = {QCOM_QMI_INDICATION,uint8_t(l.transaction),
                              uint8_t(l.transaction >> 8),0x21,0,0,0};
    if (!qcom_qrtr_send_data(&l.fileRouter,healthPort,l.fileRouter.remote_node,
                             l.healthPeer,check,sizeof check)) l.healthQueued = true;
}

bool healthCheck(const Packet &msg) {
    return msg.bytes >= QCOM_QRTR_HEADER + QCOM_QMI_HEADER && word(msg.data+20) == QCOM_QMI_HEADER &&
           word(msg.data+4) == QCOM_QRTR_DATA && word(msg.data+12) == healthPort &&
           msg.data[32] == QCOM_QMI_INDICATION;
}
