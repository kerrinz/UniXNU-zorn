// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
namespace ZornGen7StartupSelection26 {
// Offline K80 candidate composition, never phone execution authorization.
// The legacy houji firmware worker maps/controls DRV2 and claims INTID37.
// It cannot run alongside the canonical K80 RSC owner. Keep the original
// implementation for future client integration, but select no entry here.
// This does not report a successful ADSP, battery, PM or firmware operation.
constexpr bool reference_adsp_transport=false;
}
