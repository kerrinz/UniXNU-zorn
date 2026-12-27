/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7GpuccClockProbe.h"
#include "ZornGen7GpuccProxyVote.h"
namespace ZornGen7Clock {
// Private forward-stage observations. Completion means only that the two
// original native operations returned; it is not controller registration,
// clock readiness, a hardware lease or downstream-consumer completion.
struct OwnedGpuccPrefixResult {
    bool admitted=false,probe_called=false,proxy_called=false;
    GpuccProbeResult probe{};
    GpuccProxyResult proxy{};
    bool source_prefix_complete=false;
};
}
