// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
// Standard XNU software admission only,never GPU hardware/session authority.
// Call in the actual opening task context,without driver gates. The original
// IOServiceOpen MACF/filter/owner checks still execute after newUserClient.
IOReturn ZornGen7AdmitTaskService26(IOService &,task_t actualOpeningTask,UInt32 type);
IOReturn ZornGen7AdmitTaskClient26(IOUserClient &,task_t actualOpeningTask,UInt32 type);
