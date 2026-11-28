// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "IrisVideoResources26.h"
namespace {
struct IrisResourcesStorage26 {
    OSObject *treeOwner=nullptr;
    bool startupAttempted=false; // Protected by the board startup gate.
    IrisVideoResources26 *owner=nullptr;
    IOService *providers[4]{};
    IOMemoryMap *map=nullptr, *vidcMap=nullptr;
    bool attempted=false,ready=false,borrowed=false,retired=false,retained=false;
};
}
