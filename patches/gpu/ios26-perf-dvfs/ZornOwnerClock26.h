// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornHandover26.h"

// NativeAdrenoRingClock is supplied by the caller. The issuer holds the
// selected context throughout the synchronous waitAll call. No global
// pointer to this stack object is ever published.
struct ZornOwnerClock26 {
    const NativeAdrenoRingClock *original;
    ZornHandover26::Drain *profile;
    int (*adaptiveIdle)(void *, ZornHandover26::Drain &) = nullptr;
    static uint64_t now(void *p)
    {
        const auto &c = *static_cast<ZornOwnerClock26 *>(p)->original;
        return c.now_us(c.cookie);
    }
    static int idle(void *p)
    {
        auto &c = *static_cast<ZornOwnerClock26 *>(p);
        return c.profile->delay([&] { return now(p); },
            [&] {
                if (c.adaptiveIdle && c.profile->budgetUs)
                    return c.adaptiveIdle(c.original->cookie, *c.profile);
                return c.original->idle(c.original->cookie);
            });
    }
    static ZornHandover26::Drain *get(const NativeAdrenoRingClock *);
};

// Keep callback identity checks in the same translation unit as construction.
// Other submitters also pass clocks with unrelated cookies.
#ifdef ZORN_OWNER_CLOCK_IMPLEMENTATION
ZornHandover26::Drain *ZornOwnerClock26::get(const NativeAdrenoRingClock *c)
{
    if (!c || !c->cookie || c->now_us != now || c->idle != idle) return nullptr;
    return static_cast<ZornOwnerClock26 *>(c->cookie)->profile;
}
#endif
