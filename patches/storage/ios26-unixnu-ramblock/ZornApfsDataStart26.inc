// K80 enters here after its signed HFSX root is mounted and before starting PID 1.
static unsigned
zorn26_start_apfs_data_media()
{
    // OSKext resolves the filesystem's recorded dependencies. Publish its IOKit
    // personalities before the seeded disk so the volume UUID can be matched.
    const OSReturn status = OSKext::loadKextWithIdentifier("com.apple.filesystems.apfs",
        false, false, kOSKextExcludeNone, kOSKextExcludeNone);
    if (status != kOSReturnSuccess) {
        IOLog("K80 Data: APFS startup failed (0x%x)\n", (unsigned)status);
        return 5;
    }
    return zorn26_install_retained_personalities();
}
