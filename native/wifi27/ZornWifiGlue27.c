// SPDX-License-Identifier: BSD-2-Clause-Patent
// K80 iOS 27 glue symbols for WifiNet.cpp against UniXNU-zorn/drivers/Ath12kWifi.
#include <stdint.h>

int boot_kthread_report(const char *name, char *out, unsigned size) {
    (void)name;
    if (out && size) out[0] = 0;
    return 1;
}

unsigned boot_cpu_kick(char *out, unsigned size) {
    if (out && size) out[0] = 0;
    return 0;
}

__attribute__((weak))
void nw_wifi_country_get(char out[3]) {
    if (out) {
        out[0] = 'X';
        out[1] = 'X';
        out[2] = '\0';
    }
}

__attribute__((weak))
int nw_wifi_teardown_pending(void) {
    return 0;
}

void sheng_wifi_awdl_radio_power(int on) {
    (void)on;
}
