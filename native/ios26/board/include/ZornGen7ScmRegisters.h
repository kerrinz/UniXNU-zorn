/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_SCM_REGISTERS_H
#define ZORN_GEN7_SCM_REGISTERS_H
#include "ZornGen7Smccc.h"

/* Source port of the register case of MiCode d9e81e6 __scm_smc_call and its
 * Qualcomm interrupted-call register handling. These are private source APIs,
 * not Linux-structure aliases, a full SCM/PAS backend or an ownership provider.
 * No service ID, convention, command, address or capability is supplied here.
 */
namespace ZornGen7ScmRegisters {
enum class Convention : uint32_t { Unknown, Legacy, Arm32, Arm64 };
enum class CallKind : uint32_t { Normal, Atomic, NoRetry };
struct Format { Convention convention; CallKind kind; };
/* Four slots are copied as in the actual lower source, including unused slots.
 * Caller supplies initialized metadata from a real service contract. More than
 * four arguments requires the full secure-buffer/extended-argument path.
 */
struct Descriptor {
    uint32_t service, command, argument_info, owner;
    uint64_t arguments[4];
};
enum class Status : uint32_t {
    Encoded, Returned, Invalid, UnsupportedConvention, UnsupportedCallKind,
    ExtendedArgumentsRequired, NotInterrupted
};
enum class ReturnKind : uint32_t {
    A0Zero, Interrupted, WaitQueueSleep, WaitQueueWake, Busy,
    OtherNegative, OtherNonzero
};
struct Outcome {
    ZornGen7SmcccResult raw;
    ReturnKind kind;
    uint32_t raw_returned;
};

/* Pure CPU metadata encoding, not a ready/run/claim or proof that a frame is
 * eligible to execute. Unknown/Legacy never default to Arm64. Failed encoding
 * does not write output. Argument pointers, if any, gain no rights here.
 */
Status EncodeRegisterCall(const Descriptor *, const Format *, ZornGen7SmcccArgs *);

/* EXACTLY one real raw SMC if called. No invocation occurs from this source's
 * initialization and no runtime caller is selected. Before any future use,
 * the real caller must establish SMC conduit/ABI eligibility, global SCM
 * serialization, appropriate thread context, actual security authority and
 * secure-buffer lifetime/visibility. Enum values, range checks or a local gate
 * are not substitutes. The single instruction need not return within a bound.
 *
 * Consume output only after this invocation returns Status::Returned under the
 * exclusive caller gate. raw_returned means register return only; A0Zero is
 * not service availability, completed initialization or backend success.
 * Raw64 x0..x3/x6 remain unchanged; no Linux errno/32-bit normalization occurs.
 * WAITQ/BUSY/INTERRUPTED never trigger an automatic call, wait, retry or cleanup.
 */
Status InvokeOnce(const ZornGen7SmcccArgs *, Outcome *);

/* Encode a continuation only for an actually returned INTERRUPTED result.
 * original must be the frame whose retained service arguments belong to that
 * real call. Input objects must come from the same live call/lifetime; this
 * function cannot authenticate provenance or permit a resumed instruction.
 * It preserves x1..x5/x7 and carries actual returned x6, matching the QCOM
 * quirk. No resume is invoked or selected. Output unchanged on refusal.
 */
Status EncodeInterruptedContinuation(const ZornGen7SmcccArgs *original,
    const ZornGen7SmcccResult *returned, ZornGen7SmcccArgs *next);

enum class Progress : uint32_t {
    NoEntryAllowed, SoftwareRefused, RawReturned, EntryLimitReached
};
struct CallResult {
    Progress progress;
    uint32_t returned_entries, software_status_available, last_return_available;
    Status software_status;
    ZornGen7SmcccArgs last_returned_frame;
    Outcome last_return;
};
/* Implements only the QCOM INTERRUPTED protocol continuation of the same call.
 * The caller supplies the entry budget explicitly: no count/deadline default
 * or hardware timing policy is selected. Budget exhaustion preserves the last
 * real frame/result and requires the real owner to retain the live resources.
 * Every entry is still an individually unbounded raw instruction; a count is
 * not a wall-clock limit. BUSY/WAITQ/other returns are never retried or resumed.
 * No entry is made for a zero budget. There is no automatic cleanup/replay.
 * All actual owner/conduit/thread/security preconditions of InvokeOnce apply.
 */
CallResult InvokeWithInterruptedContinuation(const ZornGen7SmcccArgs *, uint32_t entry_budget);
}
#endif
