// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in MiniIOSurface.cpp after gSurfaceTable. Host tests and the
// presenter never acquire the GPU issuer while holding gSurfaceLock.
#include "ZornSurfaceAudit26.h"
ZornSurfaceAudit26::Counters ZornSurfaceAudit26::counters{};
static ZornSurfaceAudit26::Entry surfaceAudit[MINISURF_TABLE_SIZE];

extern "C" void zorn26_surface_submit(void *token, uint32_t fence, bool unmatched, bool several)
{
    auto *s = static_cast<MiniIOSurface *>(token);
    // The VM's backing match holds this exact allocation until unmap.
    if (s && s->sid && s->sid < MINISURF_TABLE_SIZE)
        surfaceAudit[s->sid].submitted(fence, unmatched, several);
}

extern "C" void zorn26_surface_observe(void *token, uint32_t generation, uint32_t producer,
                                       uint32_t tail, uint32_t completed)
{
    using namespace ZornSurfaceAudit26;
    auto *s = static_cast<MiniIOSurface *>(token);
    counters.add(Attempts);
#ifdef ZORN_SCOPED_IMPORTS
    ZornScopedImports26::receipts.sample(producer, generation);
#endif
    if (!s || !s->sid || s->sid >= MINISURF_TABLE_SIZE || !gSurfaceLock || !IOLockTryLock(gSurfaceLock)) {
        counters.add(Unknown);
        return;
    }
    if (gSurfaceTable[s->sid] != s || s->client) counters.add(Unknown);
    else surfaceAudit[s->sid].observe(counters, generation, producer,
                                      zornSurfaceFence246[s->sid], tail, completed);
    IOLockUnlock(gSurfaceLock);
}
