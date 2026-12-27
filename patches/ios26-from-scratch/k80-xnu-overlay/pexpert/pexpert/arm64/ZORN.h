// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Native XNU12377/iOS26 architecture config,independent K80 candidate.
// 16KiB CPU granule is the current source26 architecture;GPU pages remain
// their own4KiB native format. Neither is a hardware ownership/OAS grant.
#define __ARM_16K_PG__ 1
#define ZORN_IOS26 1
#define UNIXNU_IOS26 1
#define SWEET 1
#include <pexpert/arm64/BCM2837.h>
