// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
class IOService;
// true means absent selector or actual CPU staging completed. No hardware
// success is returned. false stops later optional creators for this attempt.
bool zorn26_root_platform_start(IOService *actualStartedPlatform);
