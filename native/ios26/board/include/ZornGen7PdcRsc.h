/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_PDC_RSC_H
#define ZORN_GEN7_PDC_RSC_H
#include "ZornGen7RegisterConfig.h"
namespace ZornGen7Hfi { class ColdHfiPrefix; }
namespace ZornGen7PdcRsc {
enum class SourceVariant : uint32_t { Unknown, PinnedGen7_9xNon2xRscc };
struct Inputs {
    ZornGen7RegisterConfig::Region pdc,rscc;
    volatile uint64_t *actual_shared_gmu_flags;
    SourceVariant source;
};
enum class Assessment : uint32_t { InputUnavailable, AlreadyMarkedInActualSharedState, StoresReturnedAndSoftwareMarked };
struct Result { Assessment assessment; uint32_t register_stores_returned; };
/* Exact gen7_hwsched_gmu_first_boot PDC/RSC branch for the explicitly supported
 * non-Gen7.2 layout. No actual chip/runtime/power policy is selected by this
 * source enum. Requires real caller-provided powered/exclusive mapped PDC and
 * RSCC regions with actual source word origins and the SAME owner's real64bit
 * shared GMU flags. Never use a copied/local flag or old boot/claim as input.
 * No default physical address, ioremap, allocation, CommandDB, rate, sleep/stop
 * plan, provider instance or context/ownership grant is supplied.
 *
 * Actual bit5 is GMU_PRIV_PDC_RSC_LOADED in pinned453d8875. Its preexisting
 * software state controls the original skip; it is not readback or a power,
 * security, DMA-stop or release proof. If clear, every consumed register extent
 * is checked before any store. The source two PDC writes precede its seventeen
 * RSCC writes, with unchanged words/Gen7.9.x branch and raw little-endian stores.
 * Like _regwrite/__raw_writel, this adds no posted-write acknowledgement/barrier.
 * The original relaxed set_bit is mirrored only after all stores return, using
 * a lock-free native atomic OR that preserves other actual shared flags. It
 * does not publish first-boot/GPU/HFI readiness or establish cross-device
 * visibility. The real caller must preserve the flags/windows/owner on failure
 * and on accesses that never return. One attempt; no unmap/free, rollback,
 * counter/trace/log, new retry, reset or power/OOB cleanup is added.
 * No register/state fixture, MMIO/native operation or device call runs in build.
 */
// Same retained source stores through genuine checked native per-access IO.
// A valid extent is not an ownership/power grant. Each write must return its
// actual access/observation result;first refusal retains all partial state.
enum class Region : uint32_t { Pdc,Rscc };
struct CheckedIo {
    void *cookie=nullptr;
    bool (*valid)(void *,Region,uint32_t)=nullptr;
    int (*write)(void *,Region,uint32_t,uint32_t)=nullptr;
};
struct CheckedInputs {CheckedIo io;volatile uint64_t *actual_shared_gmu_flags;SourceVariant source;};
enum class CheckedAssessment : uint32_t { InputUnavailable,AlreadyMarkedInActualSharedState,NativeAccessFailed,StoresReturnedAndSoftwareMarked };
struct CheckedResult {
    CheckedAssessment assessment=CheckedAssessment::InputUnavailable;
    uint32_t register_stores_returned=0;bool native_return_available=false;int native_return=0;
};
class CheckedProgram final {
public:
    explicit CheckedProgram(const CheckedInputs &inputs):inputs_(inputs){}
    CheckedResult run();
    static void *operator new(size_t,void *p)noexcept{return p;}
private:
    const CheckedInputs inputs_;bool attempted_=false;CheckedResult result_{};
};
class Program final {
    friend class ZornGen7Hfi::ColdHfiPrefix;
public:
    explicit Program(const Inputs &);
    Result run();
    Program(const Program &)=delete;
    Program &operator=(const Program &)=delete;
private:
    const Inputs inputs_;
    bool attempted_=false;
    Result result_{Assessment::InputUnavailable,0};
};
}
#endif
