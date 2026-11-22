// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornScreenProbeLaunch448.h"

static void
zorn_screen_probe_capture448(uint64_t unique, const ZornJournalVector248 *vectors, unsigned count,
    user_ssize_t written, int error, int flags)
{
    char text[96];
    if (error || flags || written <= 0 || (size_t)written > sizeof(text))
        return;
    size_t copied = 0;
    for (unsigned i = 0; i < count; ++i) {
        const user_size_t bytes = vectors[i].bytes;
        const user_addr_t address = vectors[i].address;
        if (bytes > (size_t)written - copied || (bytes &&
            (address > UINT64_MAX - bytes || copyin(address, text + copied, (size_t)bytes))))
            return;
        copied += (size_t)bytes;
    }
    if (copied == (size_t)written) {
        const unsigned result = zorn_screen_probe_result448(text, copied);
        if (result)
            zorn26_screen_probe_stderr448(unique, result);
    }
}
