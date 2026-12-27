// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace ZornScanoutTrace348 {
constexpr unsigned WindowUs = 500000;
constexpr unsigned MaxFlips = 32;
constexpr unsigned FrameWords = 4;
enum Field : unsigned {
    Status, Retain, ReadyChecks, StartUs, StopUs, Attempts, Completed, Refused,
    NoPixels, CapReached, LastTransfer, EntryPhase, RestorePhase, RestoreTransfer,
    RestoreDsiUs, TimingLost, SeededCopies, FinalConfig, Frames,
    Words = Frames + MaxFlips * FrameWords,
};
enum State : uint32_t {
    NotRun, RouteUnavailable, PublicationClosed, ProducerDeadline, WriterUnavailable,
    MappingUnavailable, EntryRefused, EntryUncertain, Active, TransferUncertain,
    RestoreUncertain, Restored,
};
static_assert(Words == 146);
}
