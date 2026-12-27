// SPDX-License-Identifier: BSD-2-Clause-Patent
// Shared frame types extracted unchanged from the retained FT3683 detector.
#pragma once
#include <stdint.h>
namespace ZornContacts {
struct Contact {uint16_t x,y,strength;uint8_t id;};
struct Frame {unsigned count=0;Contact points[10]={};};
}
