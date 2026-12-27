/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <stdint.h>
// Private kernel completion ledger. The real submit owner serializes updates
// under its issuer. Only a real observed fence AND successful import acquire
// may publish retiredFence. This ledger never authorizes GPU/MMIO access.
struct ZornGen7PresentProgress26 {uint32_t retiredFence=0;bool failed=false;};
extern "C" uint32_t zorn_gen7_present_capture_fence26(void);
extern "C" int zorn_gen7_present_begin_frame26(uint32_t);
extern "C" void zorn_gen7_present_end26(void);
class ZornGen7PresentLease26 final {
    int token_;
public:
    explicit ZornGen7PresentLease26(uint32_t f):token_(zorn_gen7_present_begin_frame26(f)){}
    ~ZornGen7PresentLease26() { release(); }
    void release()
    {
        if (token_ <= 0) return;
        token_ = 0;
        zorn_gen7_present_end26();
    }
    bool ready() const {return token_>0;}
    bool failed() const {return token_<0;}
    bool gpu() const {return token_==2;}
    ZornGen7PresentLease26(const ZornGen7PresentLease26 &)=delete;
    ZornGen7PresentLease26 &operator=(const ZornGen7PresentLease26 &)=delete;
};
