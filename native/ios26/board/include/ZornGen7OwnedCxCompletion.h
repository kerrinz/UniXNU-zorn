/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "ZornGen7RegulatorNotifiers.h"
namespace ZornGen7CxGdsc {
// Private construction/registration outcome, not a query or a wire result.
// Source notifier status retains its own availability/domain; native CPU
// allocation failure is kept distinct from a fabricated notifier errno.
struct OwnedCompletionResult {
    bool allocation_failed=false,registered=false;
    ZornGen7Rpmh::NativeNotifierResult notification{};
};
}
