/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_SCM_GPU_INIT_H
#define ZORN_GEN7_SCM_GPU_INIT_H
#include "ZornGen7ScmRegisters.h"

namespace ZornGen7ScmGpuInit {
enum class Stage : uint32_t { Input, Availability, Initialize };
enum class Assessment : uint32_t {
    InputUnavailable, SoftwareRefused, TransportIncomplete, FirmwareNonzero,
    ServiceUnavailable, InitializeReturnedZero
};
struct Result {
    Stage stage;
    Assessment assessment;
    ZornGen7ScmRegisters::Status software_status;
    uint32_t frame_available, availability_returned, initialize_returned;
    ZornGen7SmcccArgs last_frame;
    ZornGen7ScmRegisters::CallResult availability, initialize;
};
/* Unselected source implementation of the MiCode kgsl-init-regs SMC path.
 * The real caller must already hold the global SCM/secure-resource gate and
 * an eligible preemptible Darwin thread/session, with the actual SMC conduit
 * and calling convention established. This function acquires no permission.
 * Convention and gpu_request must come from actual K80 admission; no default
 * Arm64 or BCL/CLX/TSENSE/power/security feature mask is supplied.
 *
 * One availability command followed by one init command. Each command's
 * INTERRUPTED entries are bounded by the explicitly supplied per-call budget;
 * no command is replayed and no default budget/deadline is provided. Each
 * preserves its real frame/result; no probe/command is executed by initialization
 * of this code. No BUSY retry, WAITQ, ignored unsupported error, reset or cleanup
 * is performed. TransportIncomplete is not itself permission
 * to repeat/resume. last_frame is the actual encoded CPU register frame needed
 * by a future real owner, not a physical address/lease or a wire/log extension.
 *
 * InitializeReturnedZero means only that the actual init invocation returned
 * x0==0 after an advertised service. It does not attest persistent ownership,
 * register correctness, GMU/GPU startup or safe resource release.
 */
Result InitializeOverSmc(ZornGen7ScmRegisters::Convention, uint32_t gpu_request,
    uint32_t entry_budget_per_call);
}
#endif
