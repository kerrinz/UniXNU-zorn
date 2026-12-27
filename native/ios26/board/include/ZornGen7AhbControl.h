/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_AHB_CONTROL_H
#define ZORN_GEN7_AHB_CONTROL_H
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7AhbControl {
enum class Assessment : uint32_t { InputUnavailable, SourceDisabled, WritesReturned };
struct Result { Assessment assessment; uint32_t writes_returned; };
/* gen7_enable_ahb_timeout_detection source substep only, not the combined
 * controller AHB/CX-timer operation. The caller supplies the REAL CX_MISC
 * device mapping, powered exclusive lifetime and the already admitted timeout
 * field from the actual source's clock/NOC producer. No frequency, timeout,
 * register aperture, DT/owner or source-disabled default is selected here.
 * The producer admits0(disabled) or a5-bit value; zero performs NO writes and
 * is reported separately, not as completed timer/bootstrap initialization.
 * Register offsets below are relative CX_MISC words, NOT GPU/GMU origin words.
 * Bounds/shape never prove this mapping or grant power/security/MMIO rights.
 * Five ordered volatile writes may return; this is not readback, acknowledgement
 * or a guarantee that the final device write completed. An access fault/hang
 * cannot be recovered by this leaf. No retry/reset/unwind/cleanup exists.
 * This unselected source has no actual caller or mapped-buffer test fixture.
 */
Result Program(volatile void *mapped_cx_misc, size_t mapped_bytes,
    uint32_t admitted_timeout_field);
}
#endif
