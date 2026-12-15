// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Serialized by the framebuffer writer. A slot's object retain keeps its
// descriptor alive. The additional table hold prevents SID recycling while
// the surface is pending or displayed. Neither grants write exclusion.
namespace ZornDpuHandoff26 {
template<class State, class Surface, class Hold, class Release, class Transfer>
bool flip(State &s, int slot, Surface *surface, Hold hold, Release release, Transfer transfer)
{
    if (!s.active || s.uncertain || s.pendingSurface || s.pendingSlot != -1 ||
        !surface || slot < 0 || slot == s.shownSlot || surface == s.shownSurface ||
        ((s.shownSlot >= 0) != (s.shownSurface != nullptr))) return false;
    if (!hold(surface)) return false;
    s.pendingSlot = slot;
    s.pendingSurface = surface;
    // Transfer failure can mean the controller already accepted the new
    // address. Preserve BOTH table holds and both slot bindings in that case.
    if (!transfer()) return false;
    auto *prior = s.shownSurface;
    s.prevShownSlot = s.shownSlot;
    s.shownSlot = s.pendingSlot;
    s.shownSurface = s.pendingSurface;
    s.pendingSlot = -1;
    s.pendingSurface = nullptr;
    if (prior) release(prior);
    return true;
}
} // namespace ZornDpuHandoff26
