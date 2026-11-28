// SPDX-License-Identifier: BSD-2-Clause-Patent
// CPU/resource preparation only, before the video clock startup sequence.
IOReturn prepareIrisResources26(IORegistryEntry &actualRoot,OSObject &actualStableTreeOwner,int32_t *stepOut=nullptr);
IOReturn prepareIrisSuppliesFromResources26(int32_t *stepOut=nullptr);
IOReturn retireUnusedIrisResources26();
