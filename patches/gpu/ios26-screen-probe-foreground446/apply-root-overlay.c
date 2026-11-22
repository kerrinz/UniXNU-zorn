// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "common.h"
#include "abstractfile.h"
#include "hfs/hfslib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

char endianness;

static int ordinary_file(const char *name)
{
    struct stat info;
    return lstat(name, &info) == 0 && S_ISREG(info.st_mode) && info.st_nlink == 1;
}

static int update(Volume *volume, const char *name, const char *source)
{
    if (strcmp(name, "/System/Library/Extensions/NativeAdrenoMetal.clients") &&
        strcmp(name, "/System/Library/xpc/launchd.plist"))
        return 0;
    if (!ordinary_file(source))
        return 0;
    HFSPlusCatalogRecord *record = getRecordFromPath2(name, volume, NULL, NULL, FALSE);
    if (!record || record->recordType != kHFSPlusFileRecord) {
        free(record);
        return 0;
    }
    HFSPlusCatalogFile *file = (HFSPlusCatalogFile *)record;
    AbstractFile *input = createAbstractFileFromFile(fopen(source, "rb"));
    const int supported = input && file->permissions.ownerID == 0 && file->permissions.groupID == 0;
    if (supported)
        writeToHFSFile(file, input, volume);
    if (input)
        input->close(input);
    free(record);
    return supported;
}

int main(int argc, char **argv)
{
    if (argc < 5 || argc > 7 || (argc & 1) == 0 ||
        !ordinary_file(argv[1]) || !ordinary_file(argv[2]))
        return 2;
    const unsigned short marker = 1;
    endianness = *(const unsigned char *)&marker ? IS_LITTLE_ENDIAN : IS_BIG_ENDIAN;
    io_func *image = openFlatFile(argv[1]);
    if (!image)
        return 3;
    Volume *volume = openVolume(image);
    AbstractFile *archive = createAbstractFileFromFile(fopen(argv[2], "rb"));
    // HFSX 5 and the clean-unmount flag are documented in Apple TN1150.
    int ready = archive && volume && volume->volumeHeader->signature == 0x4858 &&
                volume->volumeHeader->version == 5 && (volume->volumeHeader->attributes & (1u << 8));
    for (int index = 3; ready && index + 1 < argc; index += 2)
        ready = update(volume, argv[index], argv[index + 1]);
    if (ready)
        hfs_untar(volume, archive);
    if (archive)
        archive->close(archive);
    if (volume)
        closeVolume(volume);
    CLOSE(image);
    return ready ? 0 : 4;
}
