/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7Rpmh {
// CPU data copied from an actual retained complete input. This interface
// grants no mapping/power authority and does not assert a global version.
enum class CommandDbReadStatus : uint32_t {Unavailable,Available,Missing,Capacity,Rejected};
struct CommandDbResource {uint32_t address=0;uint16_t auxBytes=0;};
class NativeCommandDbResourceReader {
public:
    virtual CommandDbReadStatus copyActualAddress(const uint8_t (&id)[8],CommandDbResource &)=0;
    virtual CommandDbReadStatus copyActualResource(const uint8_t (&id)[8],
        CommandDbResource &,void *aux,size_t capacity)=0;
protected:
    ~NativeCommandDbResourceReader()=default;
};
}
