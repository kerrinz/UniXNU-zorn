// SPDX-License-Identifier: BSD-2-Clause-Patent
// XNU kernel control socket ("org.unixnu.wifi.control") bridging userspace
// wpa_supplicant (driver_sheng.c) to Ath12kWifi's nw_cfg80211_control endpoint.
#pragma once
#include "nw_control.h"
#include "nw_control_endpoint.h"
#include <kern/locks.h>
#include <sys/errno.h>
#include <sys/kern_control.h>
#include <sys/kpi_mbuf.h>
#include <string.h>

namespace zorn_wifi_ctrl {

struct Client {
    kern_ctl_ref ref;
    uint32_t unit;
    uint64_t session;
    bool active;
};

static kern_ctl_ref gKctlRef = nullptr;
static lck_grp_t *gCtrlGrp = nullptr;
static lck_mtx_t *gCtrlLock = nullptr;
static Client gClient{};

static int mbufReader(void *ctx, void *dst, size_t len) {
    mbuf_t m = static_cast<mbuf_t>(ctx);
    return mbuf_copydata(m, 0, len, dst) == 0 ? 0 : -1;
}

static int transportSend(void *, uint64_t session, const void *data, size_t len) {
    if (!gCtrlLock) return NW_CONTROL_SEND_CLOSED;
    lck_mtx_lock(gCtrlLock);
    kern_ctl_ref ref = gClient.active && gClient.session == session ? gClient.ref : nullptr;
    uint32_t unit = gClient.unit;
    lck_mtx_unlock(gCtrlLock);
    if (!ref) return NW_CONTROL_SEND_CLOSED;
    const errno_t err = ctl_enqueuedata(ref, unit, const_cast<void *>(data), len, CTL_DATA_EOR);
    static unsigned txLogged = 0;
    if (err != 0 || txLogged < 24u) {
        ++txLogged;
        char msg[96];
        snprintf(msg, sizeof msg, "wifictl: tx len=%zu err=%d", len, err);
        zorn_wifi_log_push(msg);
    }
    if (err == 0) return NW_CONTROL_SEND_OK;
    if (err == ENOBUFS || err == EAGAIN) return NW_CONTROL_SEND_AGAIN;
    return NW_CONTROL_SEND_CLOSED;
}

static void transportWake(void *) {
    // wifiThread runs nw_wifi_step() continuously on 1ms sleep or MSI wakeup.
}

static errno_t ctlConnect(kern_ctl_ref ref, struct sockaddr_ctl *sac, void **unitinfo) {
    uint64_t sess = 0;
    const int rc = nw_wifi_control_attach(&sess);
    if (rc != 0 || !sess) {
        char msg[80];
        snprintf(msg, sizeof msg, "wifictl: connect attach failed rc=%d", rc);
        zorn_wifi_log_push(msg);
        return EBUSY;
    }
    lck_mtx_lock(gCtrlLock);
    gClient.ref = ref;
    gClient.unit = sac->sc_unit;
    gClient.session = sess;
    gClient.active = true;
    lck_mtx_unlock(gCtrlLock);
    *unitinfo = reinterpret_cast<void *>(static_cast<uintptr_t>(sess));
    char msg[96];
    snprintf(msg, sizeof msg, "wifictl: supplicant connected unit=%u sess=%llu",
        sac->sc_unit, (unsigned long long)sess);
    zorn_wifi_log_push(msg);
    return 0;
}

static errno_t ctlDisconnect(kern_ctl_ref, uint32_t unit, void *unitinfo) {
    const uint64_t sess = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(unitinfo));
    lck_mtx_lock(gCtrlLock);
    if (gClient.active && gClient.session == sess) {
        gClient.active = false;
        gClient.ref = nullptr;
        gClient.session = 0;
    }
    lck_mtx_unlock(gCtrlLock);
    if (sess) nw_wifi_control_detach(sess);
    char msg[80];
    snprintf(msg, sizeof msg, "wifictl: supplicant disconnected unit=%u sess=%llu",
        unit, (unsigned long long)sess);
    zorn_wifi_log_push(msg);
    return 0;
}

static errno_t ctlSend(kern_ctl_ref, uint32_t, void *unitinfo, mbuf_t m, int) {
    const uint64_t sess = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(unitinfo));
    const size_t len = mbuf_pkthdr_len(m);
    int rc = -1;
    if (sess && len >= NW_CONTROL_HEADER_SIZE && len <= NW_CONTROL_MAX_MESSAGE) {
        rc = nw_wifi_control_receive(sess, len, mbufReader, m);
    }
    static unsigned rxLogged = 0;
    if (rc != 0 || rxLogged < 24u) {
        ++rxLogged;
        char msg[96];
        snprintf(msg, sizeof msg, "wifictl: rx len=%zu rc=%d", len, rc);
        zorn_wifi_log_push(msg);
    }
    mbuf_freem(m);
    return rc == 0 ? 0 : EINVAL;
}

static errno_t ctlGetOpt(kern_ctl_ref, uint32_t, void *unitinfo, int opt, void *data, size_t *len) {
    static unsigned optLogged = 0;
    if (optLogged++ < 4u) {
        char msg[80];
        snprintf(msg, sizeof msg, "wifictl: getopt opt=%d len=%zu", opt, len ? *len : 0u);
        zorn_wifi_log_push(msg);
    }
    if (opt != NW_CONTROL_GET_SESSION) return ENOPROTOOPT;
    if (!len) return EINVAL;
    if (!data) { *len = sizeof(uint64_t); return 0; }
    if (*len < sizeof(uint64_t)) return EINVAL;
    const uint64_t sess = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(unitinfo));
    memcpy(data, &sess, sizeof sess);
    *len = sizeof sess;
    return 0;
}

static void ctlRcvd(kern_ctl_ref, uint32_t, void *unitinfo, int) {
    const uint64_t sess = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(unitinfo));
    if (sess) nw_wifi_control_writable(sess);
}

static bool init() {
    if (gKctlRef) return true;
    gCtrlGrp = lck_grp_alloc_init("zorn-wifi-ctrl", LCK_GRP_ATTR_NULL);
    gCtrlLock = lck_mtx_alloc_init(gCtrlGrp, LCK_ATTR_NULL);

    static const struct nw_control_transport kTransport = {
        nullptr,
        transportSend,
        transportWake,
    };
    const int trc = nw_wifi_control_transport_set(&kTransport);
    if (trc != 0) {
        char msg[80];
        snprintf(msg, sizeof msg, "wifictl: transport_set failed rc=%d", trc);
        zorn_wifi_log_push(msg);
        return false;
    }

    struct kern_ctl_reg reg{};
    strlcpy(reg.ctl_name, NW_CONTROL_NAME, sizeof reg.ctl_name);
    reg.ctl_flags = CTL_FLAG_PRIVILEGED;
    reg.ctl_sendsize = 256 * 1024;
    reg.ctl_recvsize = 256 * 1024;
    reg.ctl_connect = ctlConnect;
    reg.ctl_disconnect = ctlDisconnect;
    reg.ctl_send = ctlSend;
    reg.ctl_getopt = ctlGetOpt;
    reg.ctl_rcvd = ctlRcvd;
    const errno_t err = ctl_register(&reg, &gKctlRef);
    char msg[96];
    snprintf(msg, sizeof msg, "wifictl: registered %s err=%d", NW_CONTROL_NAME, err);
    zorn_wifi_log_push(msg);
    return err == 0;
}

}  // namespace zorn_wifi_ctrl
