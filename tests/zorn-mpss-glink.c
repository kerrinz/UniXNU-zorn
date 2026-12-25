// SPDX-License-Identifier: BSD-2-Clause-Patent
// Link the bundled ../drivers/ZornAudio/QcomGlink.c and the generated ZornMpssGlink.c.
#include "../drivers/ZornAudio/QcomGlink.h"
#include <assert.h>
#include <string.h>

int zorn_mpss_glink_poll(QcomGlink *, unsigned *);

int main(void)
{
    QcomGlink g;
    uint8_t tx[128] = {0}, rx[128] = {QCOM_GLINK_OPEN,0,42,0};
    uint32_t th = 0, tt = 0, rh = 32, rt = 0;
    unsigned acks = 0;
    qcom_glink_init(&g, (QcomGlinkFifo){&th,&tt,tx,sizeof tx},
                    (QcomGlinkFifo){&rh,&rt,rx,sizeof rx}, 0, 0);
    g.version_sent = g.version_agreed = 1;
    const char name[] = "SSM_RTR_MODEM_APPS";
    rx[4] = sizeof name;
    memcpy(rx+8,name,sizeof name);
    // Insufficient TX space must not consume or count the OPEN.
    th = 104;
    assert(!zorn_mpss_glink_poll(&g,&acks) && !acks && !rt && !g.unknown_opens);
    tt = th;
    assert(zorn_mpss_glink_poll(&g,&acks) == 1 && acks == 1 && rt == rh);
    const uint8_t ack[8] = {QCOM_GLINK_OPEN_ACK,0,42,0};
    assert(th == 112 && !memcmp(tx+104,ack,sizeof ack) && !g.channel[0].used);
    assert(!zorn_mpss_glink_poll(&g,&acks) && th == 112);
    // Only the complete, exact name is eligible.
    memcpy(rx+32,rx,32);
    rx[40] = 'X';
    rh += 32;
    assert(zorn_mpss_glink_poll(&g,&acks) == 1 && acks == 1 && th == 112);
    // The original codec remains unchanged on other DSPs.
    memcpy(rx+64,rx,32);
    rh += 32;
    assert(qcom_glink_poll(&g) == 1 && th == 112);
    const char *const channels[]={"DS","DATA1","DATA2","DATA3","DATA4","DATA11",
                                  "LOOPBACK_CTL_MPSS","modem_apps","DATA","DATA12","modem_appsX"};
    for (unsigned j=0;j<sizeof channels/sizeof channels[0];++j) {
        const unsigned size=(unsigned)strlen(channels[j])+1;
        th=tt=rt=acks=0;
        rh=(size+15)&~7u;
        rx[4]=(uint8_t)size;
        memcpy(rx+8,channels[j],size);
        assert(zorn_mpss_glink_poll(&g,&acks)==1 && rt==rh);
        assert(acks==(j<8) && th==8*acks && !g.channel[0].used);
        if (acks) assert(!memcmp(tx,ack,sizeof ack));
    }
    return 0;
}
