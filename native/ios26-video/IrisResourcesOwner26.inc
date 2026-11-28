// SPDX-License-Identifier: BSD-2-Clause-Patent
IOReturn ZornGen7DarwinBoardOwner::prepareIrisResources26(IORegistryEntry &root,OSObject &treeOwner,int32_t *stepOut)
{
    if(!callable()){if(stepOut)*stepOut=-1;return kIOReturnNotReady;}
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);auto &r=s.iris_resources;
    if(s.stage!=Stage::CpuReady || r.attempted || s.iris_supplies.attempted || s.iris_pll_rail.attempted) {
        if(stepOut)*stepOut=s.stage!=Stage::CpuReady?-2:-3;
        IORecursiveLockUnlock(s.gates.startup);return kIOReturnNotReady;
    }
    r.attempted=true;IORecursiveLockUnlock(s.gates.startup);
    IrisVideoResources26 *owner=nullptr;
    IOReturn raw=IrisVideoResources26::create(*s.platform,root,treeOwner,owner);
    if(raw && stepOut)*stepOut=-4;
    if(!raw)raw=owner->prepare(stepOut);
    IORecursiveLockLock(s.gates.startup);
    r.owner=owner; // create pins even partial native registry mutations.
    if(!raw && s.stage!=Stage::CpuReady)raw=kIOReturnNotReady;
    r.ready=raw==kIOReturnSuccess;r.retained=!r.ready;
    IORecursiveLockUnlock(s.gates.startup);return raw;
}
IOReturn ZornGen7DarwinBoardOwner::prepareIrisSuppliesFromResources26(int32_t *stepOut)
{
    if(!callable()){if(stepOut)*stepOut=200;return kIOReturnNotReady;}
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);auto &r=s.iris_resources;
    if(s.stage!=Stage::CpuReady || !r.ready || r.borrowed || r.retained || r.retired || !r.owner ||
       s.iris_supplies.attempted || s.iris_pll_rail.attempted) {
        if(stepOut)*stepOut=201;
        IORecursiveLockUnlock(s.gates.startup);return kIOReturnNotReady;
    }
    // The map and services now have a concrete resource owner. Borrow happens
    // before ARC preparation can retain any provider; failure keeps this lease.
    const bool borrowed=r.owner->borrow(*s.platform,r.providers,r.map,r.vidcMap);
    r.borrowed=borrowed;r.retained=!borrowed;
    IORecursiveLockUnlock(s.gates.startup);
    if(!borrowed){if(stepOut)*stepOut=202;return kIOReturnNotReady;}
    IOReturn raw=prepareIrisSupplies26(*r.providers[0],*r.providers[1],stepOut);
    if(!raw){raw=prepareIrisPllRail26();if(raw && stepOut)*stepOut=290;}
    if(raw){IORecursiveLockLock(s.gates.startup);r.retained=true;IORecursiveLockUnlock(s.gates.startup);}
    return raw;
}
IOReturn ZornGen7DarwinBoardOwner::retireUnusedIrisResources26()
{
    if(!callable())return kIOReturnNotReady;
    auto &s=*storage_;IORecursiveLockLock(s.gates.startup);auto &r=s.iris_resources;
    if(s.stage!=Stage::CpuReady || !r.ready || r.borrowed || r.retired || r.retained || !r.owner) {
        IORecursiveLockUnlock(s.gates.startup);return kIOReturnNotReady;
    }
    r.ready=false;IORecursiveLockUnlock(s.gates.startup);
    const auto raw=r.owner->retireUnused();
    IORecursiveLockLock(s.gates.startup);r.retired=!raw;r.retained=raw!=0;
    IORecursiveLockUnlock(s.gates.startup);return raw;
}
