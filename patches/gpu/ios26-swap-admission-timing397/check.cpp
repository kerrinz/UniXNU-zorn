#include "ZornQueueAdmission397.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include "encoder.inc"
#include "samples.inc"

namespace Q = ZornQueueAdmission397;

int main()
{
    Q::Trace trace;
    char suffix[Q::MaxBytes + 1];
    assert(!Q::format(suffix, trace, zorn26_base64_encode));
    assert(!Q::stamp(0, true) && !Q::stamp(Q::ExtraSlot, false));
    trace.startUs = Start;
    trace.note(1, Start, Start);
    assert(trace.count == 0);
    trace.note(0, 0, Q::stamp(Start, true));
    assert(trace.count == 1 && !trace.frames[0].requested && !trace.frames[0].admitted);
    for (unsigned i = 1; i < Count; ++i)
        trace.note(i, Requests[i], Q::stamp(Requests[i] + 20 + 10 * i, i % 3 == 0));
    assert(trace.count == Count);
    const auto length = Q::format(suffix, trace, zorn26_base64_encode);
    assert(length == std::strlen(suffix) && length <= Q::MaxBytes);

    char line[Q::MaxBytes + 8] = "test\r\n";
    assert(Q::append(line, 6 + length, 6, suffix, length) == 6);
    assert(std::strcmp(line, "test\r\n") == 0);
    assert(Q::append(line, sizeof(line), 6, suffix, length) == 6 + length);
    assert(std::strcmp(line + 4 + length, "\r\n") == 0);
    std::puts(suffix);

    for (unsigned i = Count; i < Q::MaxFrames; ++i)
        trace.note(i, Start + i, Q::stamp(Start + i, false));
    trace.note(Q::MaxFrames, Start, Start);
    assert(trace.count == Q::MaxFrames);
    assert(Q::format(suffix, trace, zorn26_base64_encode) == Q::MaxBytes);
}
