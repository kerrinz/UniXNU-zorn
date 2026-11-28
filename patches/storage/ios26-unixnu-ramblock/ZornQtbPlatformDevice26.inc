// K80 promotes gpu-qtb in place and attaches it to its actual SMMU controller.
// Keep the IOPlatformDevice class required by the QTB fence owner's checks.
static bool
zornIsControllerQtb(const IOPlatformDevice *nub, const IORegistryEntry *provider)
{
    if (!provider) {
        return false;
    }
    OSSharedPtr<const OSSymbol> name(nub->copyName(gIODTPlane), OSNoRetain);
    if (!name || !name->isEqualTo("gpu-qtb")) {
        return false;
    }
    OSSharedPtr<IORegistryEntry> parent(nub->copyParentEntry(gIODTPlane), OSNoRetain);
    return parent.get() == provider;
}

bool
IOPlatformDevice::compareName(OSString *name, OSString **matched) const
{
    OSSharedPtr<IORegistryEntry> parent(copyParentEntry(gIOServicePlane), OSNoRetain);
    if (auto expert = OSDynamicCast(IOPlatformExpert, parent.get())) {
        return expert->compareNubName(this, name, matched);
    }
    return zornIsControllerQtb(this, parent.get()) &&
        (IODTCompareNubName(this, name, matched) || IORegistryEntry::compareName(name, matched));
}

IOService *
IOPlatformDevice::matchLocation(IOService *)
{
    return this;
}

IOReturn
IOPlatformDevice::getResources()
{
    OSSharedPtr<IORegistryEntry> parent(copyParentEntry(gIOServicePlane), OSNoRetain);
    if (auto expert = OSDynamicCast(IOPlatformExpert, parent.get())) {
        return expert->getNubResources(this);
    }
    if (!zornIsControllerQtb(this, parent.get())) {
        return kIOReturnNotAttached;
    }
    if (!getDeviceMemory() && !IODTResolveAddressing(this, "reg", nullptr)) {
        return kIOReturnNotFound;
    }
    return kIOReturnSuccess;
}
