// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornDpuCommandTransfer339.h"
#include "ZornSurfaceAudit26.h"

// One read-only sample under the native writer grant. Interrupt status is
// sticky. Never clear it, wait on it or count it as a latched frame.
namespace ZornSurfaceAudit26 {
template<class Port, class Live>
void probe(Counters &c, Port &p, Live live, uint32_t back, uint32_t stride)
{
    namespace D = ZornDpuCommandTransfer339;
    uint32_t config, a, b, sa, sb, flush, ctl, dsi, host, before, after;
    if (!p.lease() || !p.readIntf(D::AutoRefreshConfig, config) || !live(config) ||
        !p.readIntf(D::InterfaceFrames, before) || !p.readMdp(D::Vig0Source, a) ||
        !p.readMdp(D::Vig1Source, b) || !p.readMdp(D::Vig0Stride, sa) ||
        !p.readMdp(D::Vig1Stride, sb) || !p.readMdp(D::CtlFlush, flush) ||
        !p.readMdp(D::Interrupt2Status, ctl) || !p.readDsi(D::DsiInterrupt, dsi) ||
        !p.readDsi(D::DsiHostStatus, host) || !p.readIntf(D::InterfaceFrames, after) ||
        !p.lease()) {
        c.add(Unavailable);
        return;
    }
    c.add(Sampled);
    if (a != back || b != back || (sa & 0xffffu) != stride || (sb & 0xffffu) != stride)
        c.add(Mismatch);
    if (flush & D::VigFlush) c.add(Pending);
    if (ctl & D::CtlDone) c.add(Ctl);
    if (dsi & D::DsiDone) c.add(Done);
    if (dsi & D::DsiError) c.add(Error);
    if (host & D::DsiMdpBusy) c.add(Busy);
    if (before != after) c.add(Crossed);
}
} // namespace ZornSurfaceAudit26
