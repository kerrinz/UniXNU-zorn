// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "common.h"
#include "abstractfile.h"
#include "hfs/hfslib.h"
#include <stdlib.h>
#include <sys/stat.h>

char endianness;

int main(int argc, char **argv)
{
    struct stat info;
    if (argc != 2 || lstat(argv[1], &info) || !S_ISREG(info.st_mode) || info.st_nlink != 1)
        return 2;
    const unsigned short marker = 1;
    endianness = *(const unsigned char *)&marker ? IS_LITTLE_ENDIAN : IS_BIG_ENDIAN;
    io_func *image = openFlatFile(argv[1]);
    if (!image) return 3;
    Volume *volume = openVolume(image);
    int ok = volume && volume->volumeHeader->signature == 0x4858 &&
        volume->volumeHeader->version == 5 && (volume->volumeHeader->attributes & (1u << 8));
    HFSPlusCatalogRecord *record = ok ?
        getRecordFromPath2("/containers/Bundle", volume, NULL, NULL, FALSE) : NULL;
    ok = record && record->recordType == kHFSPlusFolderRecord;
    if (ok) {
        HFSPlusCatalogFolder *folder = (HFSPlusCatalogFolder *)record;
        ok = folder->permissions.ownerID == 0 && folder->permissions.groupID == 0 &&
             folder->permissions.fileMode == (S_IFDIR | 0755) && folder->valence == 0;
    }
    free(record);
    if (ok) ok = chownFile("/containers/Bundle", 33, 33, volume);
    if (volume) closeVolume(volume);
    CLOSE(image);
    return ok ? 0 : 4;
}
