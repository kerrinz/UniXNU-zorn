/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ScmConvention.h"
namespace ZornGen7ScmConvention {
Result Resolve(uint32_t budget)
{
    using namespace ZornGen7ScmRegisters;
    Result result;if(!budget)return result;
    constexpr Descriptor query{6,1,1,2,{0x02000601u,0,0,0}};
    for(unsigned i=0;i<2;++i) {
        const auto convention=i==0?Convention::Arm64:Convention::Arm32;
        const Format format{convention,CallKind::Atomic};
        const auto encoded=EncodeRegisterCall(&query,&format,&result.frames[i]);
        if(encoded!=Status::Encoded){result.assessment=Assessment::SoftwareRefused;return result;}
        result.frameAvailable[i]=true;
        result.calls[i]=InvokeWithInterruptedContinuation(&result.frames[i],budget);
        const auto &call=result.calls[i];result.returned[i]=call.last_return_available;
        if(call.progress!=Progress::RawReturned || !call.last_return_available || !call.last_return.raw_returned) {
            result.assessment=call.progress==Progress::SoftwareRefused?Assessment::SoftwareRefused:Assessment::TransportIncomplete;
            return result;
        }
        const auto &returned=call.last_return;
        if(returned.kind==ReturnKind::Interrupted || returned.kind==ReturnKind::Busy ||
           returned.kind==ReturnKind::WaitQueueSleep || returned.kind==ReturnKind::WaitQueueWake) {
            result.assessment=Assessment::TransportIncomplete;return result;
        }
        if(returned.kind!=ReturnKind::A0Zero){result.assessment=Assessment::FirmwareNonzero;return result;}
        // Actual __get_convention requires result[0]==1, not arbitrary nonzero.
        if(returned.raw.x1==1) {
            result.convention=convention;result.assessment=Assessment::Resolved;return result;
        }
    }
    result.assessment=Assessment::Unsupported;return result;
}
}
