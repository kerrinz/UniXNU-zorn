// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "ZornUiSceneWire269.h"
#include "ZornDisplayTiming318.h"
#include "ZornPanelTe320.h"
#include "ZornDpuHandoff321.h"
#include "ZornDisplayResourceWire322.h"
#include "ZornDisplayLeaseProbe325.h"
#include "ZornDisplayClockRead334.h"
#include "ZornDisplayHeldTiming335.h"
#include "ZornDisplaySmmu336.h"
#include "ZornRuntimeDisplayCadence344.h"
#include "ZornScanoutHandoff345.h"
#include "ZornScanoutTrace348.h"
#include "ZornScanoutPhase349.h"

namespace ZornManualWire313 {
constexpr unsigned Samples = 9;
constexpr unsigned PresentWords = 160;
constexpr unsigned TouchWords = 12;
constexpr unsigned TouchEnd = PresentWords + Samples * (1 + TouchWords);
constexpr unsigned CostWords = 16;
constexpr unsigned TimingStart = TouchEnd + Samples * (1 + CostWords);
constexpr unsigned TouchGpiStart = TouchEnd + ZornScanoutPhase349::Words;
constexpr unsigned TouchSmmuStart = TouchGpiStart + 3;
static_assert(TouchSmmuStart + 8 == TimingStart);
constexpr unsigned TimingWords = ZornDisplayTiming318::Words;
constexpr unsigned TeStart = TimingStart + Samples * TimingWords;
constexpr unsigned HeldTimingStart = TeStart + ZornPanelTe320::Words;
constexpr unsigned ResourcesStart = HeldTimingStart + ZornDisplayHeldTiming335::Words;
constexpr unsigned LeaseStart = ResourcesStart + ZornDisplayResources322::Words;
constexpr unsigned ClockStart = LeaseStart + ZornDisplayLeaseProbe325::Words;
constexpr unsigned Words = ClockStart + ZornDisplayClockRead334::Words;
constexpr unsigned Bytes = 32 + 4 * Words;
static_assert(ZornDisplayHeldTiming335::Used + ZornDisplaySmmu336::Words <= ZornDisplayHeldTiming335::Words);
constexpr unsigned ScanoutStart = TeStart + ZornRuntimeDisplayCadence344::Words;
constexpr unsigned TouchRoundTripStart = TimingStart;
constexpr unsigned TouchRoundTripWords = 7;
constexpr unsigned LiveTraceStart = TimingStart + TimingWords;
static_assert(TouchRoundTripStart + TouchRoundTripWords <= LiveTraceStart);
static_assert(LiveTraceStart + ZornScanoutTrace348::Words == ScanoutStart);
static_assert(Bytes <= 3072, "Physical timing packet must fit one existing CDC frame");

inline unsigned packet(char *out, unsigned cap, const uint32_t (&values)[Words],
                       const uint8_t (&tag)[16])
{
    if (!out || cap < Bytes) return 0;
    auto *p = reinterpret_cast<uint8_t *>(out);
    memcpy(p, "K80FT370", 8);
    memcpy(p + 8, tag, 16);
    for (unsigned i = 0; i < Words; ++i) zorn_panic_le236(p, 24 + 4 * i, values[i]);
    zorn_panic_le236(p, Bytes - 8, zorn_panic_crc236(p, Bytes - 8));
    zorn_panic_le236(p, Bytes - 4, 370);
    return Bytes;
}
}
