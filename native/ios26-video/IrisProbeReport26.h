/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>

struct IrisProbeSnapshot26 {
    const char *stage;
    bool returned;
    uint32_t status;
    int32_t source;
};
extern "C" IrisProbeSnapshot26 zorn26_iris_probe_snapshot();

// One attempt per boot. Stage names have static lifetime. Terminal fields
// have a single writer and become immutable before publication.
struct IrisProbeReport26 {
    const char *active = "not-scheduled";
    IrisProbeSnapshot26 terminal{};
    bool finished = false;

    void enter(const char *stage) {
        __atomic_store_n(&active, stage, __ATOMIC_RELEASE);
    }
    void finish(const char *stage, uint32_t status, int32_t source) {
        terminal = {stage, true, status, source};
        __atomic_store_n(&finished, true, __ATOMIC_RELEASE);
    }
    IrisProbeSnapshot26 snapshot() const {
        if (__atomic_load_n(&finished, __ATOMIC_ACQUIRE)) return terminal;
        return {__atomic_load_n(&active, __ATOMIC_ACQUIRE), false, 0, INT32_MIN};
    }
};
