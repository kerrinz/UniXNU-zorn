/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef ZORN_GEN7_COLD_BOOT_PROPOSAL_H
#define ZORN_GEN7_COLD_BOOT_PROPOSAL_H
#include <stdint.h>

/* OWNER-APPROVED OFFLINE SOURCE ONLY. No backend implementation, instance, registration,
 * runtime selection, ownership grant or hardware execution is supplied.
 *
 * A future Darwin backend must establish actual resource/epoch ownership and
 * the exclusive normal-thread gate before this sequence is entered. The real
 * owner, mappings, tables, firmware and callbacks must survive uncertain failure.
 * A successful callback is a software contract result, not an ownership token.
 * No firmware pointer from pre-EBS may implement this interface in Darwin.
 */
namespace ZornGen7ColdBoot {
class HwschedRunningBandwidthBackend;
enum class Disposition : uint32_t { Complete, Failed, Unavailable };
enum class StatusDomain : uint32_t { Unavailable, Darwin32, Platform32, Platform64 };
struct OperationResult {
    Disposition disposition;
    StatusDomain domain;
    uint32_t raw_status_available;
    uint64_t raw_status;
};

/* Every operation is REQUIRED and has no default or success implementation.
 * Complete requires the backend's source-defined next-stage preconditions;
 * raw zero alone, a source flag or a cached DT description is insufficient.
 * Void/log-only Linux operations cannot acquire a fabricated zero status.
 * Optional Linux paths must follow actual K80 feature/version/epoch admission
 * within the backend; this interface chooses no feature, rate or geometry.
 */
class Backend {
public:
    virtual ~Backend() = default;
    virtual OperationResult loadProcessorFirmware() = 0;
    virtual OperationResult prepareHostResources() = 0;
    virtual OperationResult sendAcdState() = 0;
    virtual OperationResult enableCxDomain() = 0;
    virtual OperationResult enableGmuClocks() = 0;
    virtual OperationResult programAhbTimeoutAndCxTimer() = 0;
    virtual OperationResult loadGmuFirmwareAndShadow() = 0;
    virtual OperationResult loadPdcAndRscIfRequired() = 0;
    virtual OperationResult initializeSecurityRegisters() = 0;
    virtual OperationResult configureGmuRegisters() = 0;
    /* The OEM reads DTCM metadata before CM3 start. This does not by itself
     * negotiate an HFI protocol or establish a live firmware ownership epoch.
     */
    virtual OperationResult readLoadedGmuVersionMetadata() = 0;
    virtual OperationResult prepareInterruptsAndBootstrapBandwidth() = 0;
    virtual OperationResult startGmuFirmware() = 0;
    virtual OperationResult startHfiAndServiceActualRequests() = 0;
    virtual OperationResult establishRunningClockAndBandwidth() = 0;
    virtual OperationResult startGpuMmu() = 0;
    virtual OperationResult acquireGpuOob() = 0;
    virtual OperationResult configureGpuAndProcessorRegisters() = 0;
    virtual OperationResult startGpuProcessorFirmware() = 0;
    virtual OperationResult releaseSuccessfulGpuOob() = 0;
    virtual OperationResult publishFirstBootSoftwareState() = 0;
};

enum class Stage : uint32_t {
    None, ProcessorFirmware, HostResources, Acd, Cx, Clocks, AhbAndTimer,
    GmuFirmware, PdcAndRsc, SecurityRegisters, GmuRegisters, LoadedVersionMetadata,
    InterruptsAndBootstrapBandwidth, GmuStart, HfiStart, RunningClockAndBandwidth,
    GpuMmu, GpuOob, GpuRegisters, GpuProcessorStart, GpuOobRelease, SoftwarePublication
};
enum class State : uint32_t { Fresh, Running, FailedRequiresRetention, UnavailableRequiresRetention, SequenceReturnedComplete };
struct Outcome {
    State state;
    Stage stage;
    OperationResult last_operation;
    uint32_t repeated_call;
};

/* Owner-approved offline controller policy:
 * - one attempt from an already established normal-thread/exclusive session;
 * - stop forward progress on Failed or Unavailable, retain the exact result;
 * - no inferred clock/domain/OOB/IRQ disable, stop, reset, free or retry;
 * - the real owner remains responsible for all resources after return.
 * This differs from Linux's platform-specific unwind. The owner approved only
 * this unselected source variant; compiling it does not select a K80 runtime.
 */
class Sequence final {
    friend class HwschedRunningBandwidthBackend;
public:
    Sequence() = default;
    ~Sequence() = default;
    Sequence(const Sequence &) = delete;
    Sequence &operator=(const Sequence &) = delete;
    Outcome run(Backend &);
private:
    Outcome outcome_{State::Fresh, Stage::None,
        {Disposition::Unavailable, StatusDomain::Unavailable, 0, 0}, 0};
    bool apply(Stage, OperationResult);
};
}
#endif
