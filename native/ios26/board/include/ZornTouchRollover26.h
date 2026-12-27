// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornTouchTypes.h"
namespace ZornTouchRollover26 {
// Called only after validFrame admitted both bounded,unique-ID snapshots.
// Keep current observed positions for identities that continue across this
// real frame. No sensor/HID/provider object,allocation or synthetic lift.
inline ZornContacts::Frame continuing(const ZornContacts::Frame &current,
                                     const ZornContacts::Frame &previous)
{
    ZornContacts::Frame held = {};
    for (unsigned i = 0; i < current.count; ++i) {
        for (unsigned j = 0; j < previous.count; ++j) {
            if (current.points[i].id == previous.points[j].id) {
                held.points[held.count++] = current.points[i];
                break;
            }
        }
    }
    return held;
}
}
