/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7Rpmh {
// CPU data copied from an actual retained complete input. This interface
// grants no mapping/power authority and does not assert a global version.
enum class CommandDbReadStatus : uint32_t {Unavailable,Available,Missing,Capacity,Rejected};
struct CommandDbResource {uint32_t address=0;uint16_t auxBytes=0;uint32_t matchingEntries=0;};
class NativeCommandDbResourceReader {
public:
    virtual CommandDbReadStatus copyActualStandalone(bool &)=0;
    virtual CommandDbReadStatus copyActualAddress(const uint8_t (&id)[8],CommandDbResource &)=0;
    // Metadata and exactly the consumed bounded AUX prefix;zero consumption
    // describes a real resource without inventing a successful address lookup.
    virtual CommandDbReadStatus copyActualAuxPrefix(const uint8_t (&id)[8],
        CommandDbResource &,void *aux,size_t capacity,size_t consumedBytes)=0;
    virtual CommandDbReadStatus copyActualResource(const uint8_t (&id)[8],
        CommandDbResource &,void *aux,size_t capacity)=0;
protected:
    ~NativeCommandDbResourceReader()=default;
};
}
