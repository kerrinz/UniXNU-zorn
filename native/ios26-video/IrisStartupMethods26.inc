/* SPDX-License-Identifier: GPL-2.0-only */
private:
    void scheduleIrisProbeLocked26();
    IOReturn probeIrisBeforeFirmware26(IORegistryEntry &root, OSObject &treeOwner,
        const char *&stage, int32_t &sourceError);
public:
