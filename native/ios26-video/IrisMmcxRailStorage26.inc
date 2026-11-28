/* SPDX-License-Identifier: GPL-2.0-only */
#include "../clock/NativeOwnedVddSupply.h"
namespace {
struct IrisMmcxRailStorage26 {
    IrisPllRailStorage26 rail;
    ZornGen7Rpmh::NativeOwnedVddSupply *backend=nullptr;
};
}
