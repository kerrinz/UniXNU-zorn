// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "ZornGopLiveSession348.h"
#include "ZornQueueAdmission397.h"
#include "ZornScanoutLive348.h"
#include "ZornEarlyDsiTiming381.h"

namespace Live = ZornGopLiveSession348;
namespace R = ZornScanoutTrace348;
namespace D = ZornDpuAutoRefreshTransfer340;
namespace S = ZornSustainedScanout400;

struct FakePort {
    enum Outcome { Complete, Refuse, Uncertain } outcome = Complete;
};

// The production transfer callback and real buffer ownership run against a
// simulated DSI result. The existing wire fixture tests actual register policy.
namespace ZornScanoutLive348 {
bool present(FakePort &port, Ownership &buffers, uint64_t seq, uint32_t swap,
             uint32_t target, uint64_t queued, uint64_t ready, uint32_t (&result)[Dpu::Words],
             uint64_t deadline, uint32_t *, Dpu::IdleWait *idle, Dpu::Mode,
             Dpu::PendingFlushNotice notice, void *context)
{
    assert(ready + 300 < deadline);
    assert(buffers.stage(seq, swap, target, queued, ready));
    idle->attempted = true;
    idle->elapsedUs = 200;
    if (port.outcome == FakePort::Refuse) {
        buffers.rejectBeforeProgram(seq);
        result[Dpu::Status] = Dpu::PriorDsiNotIdle;
        return false;
    }
    idle->idle = true;
    assert(buffers.program(seq, ready + 100));
    if (notice) notice(context);
    if (port.outcome == FakePort::Uncertain) {
        buffers.markUncertain();
        result[Dpu::Status] = Dpu::ObservationLost;
        return false;
    }
    result[Dpu::Status] = Dpu::TransferObserved;
    return buffers.complete(seq, target, target, 1, true, ready + 300);
}
}

struct Context { FakePort &port; };
constexpr auto liveMode = D::Mode::LiveOneTe;
static const auto transfer =
#include "transfer.inc"
;

static S::Summary published{1000000, 13000000, 1000100, 12999700, 1400, 1395, 5, 12, 11, 0};
static bool zorn26_sustained_scanout_snapshot400(S::Summary &out)
{
    out = published;
    return true;
}

static unsigned appendNativeField(char *line, unsigned cap, unsigned size)
{
#include "append.inc"
    return size;
}

static void checkAppend()
{
    char line[128] = "other=1\r\n";
    const unsigned size = unsigned(strlen(line));
    assert(appendNativeField(line, size+1, size) == size);
    assert(strcmp(line, "other=1\r\n") == 0);
    const unsigned appended = appendNativeField(line, sizeof(line), size);
    assert(appended == strlen(line));
    assert(strncmp(line, "other=1,ls400=", 14) == 0);
    assert(strstr(line, "/578/573/5/c/b/0\r\n") != nullptr);
}

uint32_t displayLeasePhase325 = 2;
uint32_t displayLiveTrace348[R::Words]{};
uint32_t displayLivePhase349[ZornScanoutPhase349::Words]{};
extern "C" uint32_t zorn26_live_scanout_period381() { return 1; }
#include "legacy.inc"

static void checkLegacyExports()
{
    namespace E = ZornEarlyDsiTiming381;
    namespace Phase = ZornScanoutPhase349;
    uint32_t trace[R::Words]{}, phase[Phase::Words]{}, early[E::Words]{};
    displayLiveTrace348[R::Status] = R::Restored;
    displayLiveTrace348[R::Attempts] = 2;
    displayLivePhase349[Phase::AdmitStatus] = Phase::Admitted;
    // The legacy binary snapshot omits a prefix that cannot prove final parity.
    zorn26_display_live_trace348(trace);
    zorn26_display_live_phase349(phase);
    assert(!trace[R::Attempts] && !phase[Phase::AdmitStatus]);
    assert(zorn26_early_dsi_snapshot381(early) && early[E::Attempts] == 2);
    published.result = R::TransferUncertain;
    displayLiveTrace348[R::Status] = R::TransferUncertain;
    assert(!zorn26_early_dsi_snapshot381(early));
    published.attempts = 2;
    zorn26_display_live_trace348(trace);
    zorn26_display_live_phase349(phase);
    assert(trace[R::Attempts] == 2 && phase[Phase::AdmitStatus] == Phase::Admitted);
}

void drive(bool endEarly, bool terminal, bool countCap, bool missedDeadline)
{
    namespace Phase = ZornScanoutPhase349;
    constexpr uint64_t start = 1000000;
    uint32_t trace[R::Words]{}, phase[Phase::Words]{};
    FakePort port{};
    Context context{port};
    Live::Session session{trace, phase, &context, nullptr, transfer, nullptr};
    session.traceDeadline = start + R::WindowUs;
    session.deadline = start + S::DurationUs;
    session.deadlineUs = session.deadline;
    const unsigned spacing = countCap ? 6000 : (missedDeadline ? 8500 : 8300);
    const unsigned limit = endEarly ? 3 : (terminal ? 81 : S::MaxAttempts + 1);
    unsigned notices = 0;
    for (unsigned i = 0; i < limit; ++i) {
        const uint64_t now = start + i * spacing;
        if (!session.canDraw(now)) break;
        session.sampleAttempt = session.canSample(now);
        port.outcome = i % 17 == 5 ? FakePort::Refuse : FakePort::Complete;
        if (terminal && i + 1 == limit) port.outcome = FakePort::Uncertain;
        uint32_t guard = 0;
        const uint32_t address = session.buffers.writableAddress();
        (void)session.transfer(session, i + 1, address, now - 100, now, guard,
                               [](void *n) { ++*static_cast<unsigned *>(n); }, &notices);
        assert(notices == session.sustained.attempts - session.sustained.refused);
    }
    const auto &result = session.sustained;
    assert(trace[R::Attempts] == (endEarly ? 3 : R::MaxFlips));
    assert(trace[R::Completed] + trace[R::Refused] == trace[R::Attempts]);
    assert(phase[Phase::PriorDsiWaitAttempts] == trace[R::Attempts]);
    assert(result.attempts == result.completed + result.refused + unsigned(terminal));
    assert(result.firstDoneUs == start + 300 && result.lastDoneUs >= result.firstDoneUs);
    if (terminal) {
        assert(!session.canDraw(start) && !session.buffers.writableAddress());
        assert(result.lastTransfer == D::ObservationLost && trace[R::LastTransfer] == D::TransferObserved);
    } else if (countCap) {
        assert(result.attempts == S::MaxAttempts && !session.canDraw(start + 20000));
    } else if (missedDeadline) {
        assert(result.attempts < S::MaxAttempts && result.attempts > 1000);
        assert(!session.canDraw(session.deadline));
    }
    if (!endEarly) assert(!session.canSample(start) && result.attempts > trace[R::Attempts]);
}

int main()
{
    drive(true, false, false, false);
    drive(false, true, false, false);
    drive(false, false, true, false);
    drive(false, false, false, true);
    checkAppend();
    checkLegacyExports();
    printf("PASS production transfer accounting, 32-row prefix, sustained limits, late retention\n");
}
