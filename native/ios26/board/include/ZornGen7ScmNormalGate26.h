// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <IOKit/IOLocks.h>
// Native CPU serialization for participating normal SCM sequences only.
// No mapping,power/security,foreign-caller exclusion or firmware result is
// granted here. Independent watchdog/PSCI/atomic paths are not intercepted.
// Lock order: startup (where required),session,then normal sequence. Never
// enter a session API from a caller already holding this sequence gate.
class ZornGen7ScmNormalSequence26 final {
public:
    static bool prepare();
    static bool heldByCurrentThread();
    ZornGen7ScmNormalSequence26()=default;
    ~ZornGen7ScmNormalSequence26(){release();}
    ZornGen7ScmNormalSequence26(const ZornGen7ScmNormalSequence26 &)=delete;
    ZornGen7ScmNormalSequence26 &operator=(const ZornGen7ScmNormalSequence26 &)=delete;
    bool acquire();
    void release();
private:
    IORecursiveLock *held_=nullptr;
};
