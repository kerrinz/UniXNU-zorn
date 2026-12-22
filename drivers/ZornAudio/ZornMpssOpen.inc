// SPDX-License-Identifier: BSD-2-Clause-Patent
// K80 qcom_glink_rx_open acknowledges the remote OPEN before rpmsg
// registration, including channels with no bound driver. This list is
// limited to the other endpoints on the stock zorn MPSS edge. No local
// OPEN, receive intents, or service payloads. Leave RX intact on TX full.
static const char *const passive[] = {
    "SSM_RTR_MODEM_APPS", "DS", "DATA1", "DATA2", "DATA3", "DATA4",
    "DATA11", "LOOPBACK_CTL_MPSS", "modem_apps"
};
if (avail < align8(8 + n)) return 0;
if (n < sizeof name && !name[n-1]) {
    for (unsigned j=0; j<sizeof passive/sizeof passive[0]; ++j) {
        unsigned i=0;
        while (i+1<n && passive[j][i] && name[i]==passive[j][i]) ++i;
        if (i+1!=n || passive[j][i]) continue;
        if (command(g,QCOM_GLINK_OPEN_ACK,param1,0)) return 0;
        ++*acks;
        break;
    }
}
