// SPDX-License-Identifier: BSD-2-Clause-Patent
// MiniIOSurface.cpp, with gSurfaceTable and surfaceAudit in scope.
#include "ZornScanLease26.h"
static ZornScanLease26::Access scanAccess[MINISURF_TABLE_SIZE];
extern "C" bool zorn26_scan_hold(MiniIOSurface *s)
{
    if (!s || !gSurfaceLock) return false;
    IOLockLock(gSurfaceLock);
    const auto id = s->sid;
    const bool ok = id && id < MINISURF_TABLE_SIZE && gSurfaceTable[id] == s &&
        !s->client && surfaceAudit[id].generation && scanAccess[id].acquire(surfaceAudit[id].maps);
    IOLockUnlock(gSurfaceLock);
    return ok;
}
extern "C" void zorn26_scan_drop(MiniIOSurface *s)
{
    if (!s || !gSurfaceLock || s->sid >= MINISURF_TABLE_SIZE) return;
    IOLockLock(gSurfaceLock);
    if (gSurfaceTable[s->sid] == s) scanAccess[s->sid].held = false;
    IOLockUnlock(gSurfaceLock);
}
extern "C" bool zorn26_owned_backing(void *p)
{
    return p && !static_cast<MiniIOSurface *>(p)->client;
}
