/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Read-only use of libdmg-hfsplus's public filesystem reader, not a mount. */
#include "common.h"
#include "abstractfile.h"
#include "hfs/hfslib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "ZornStockPersonaTemplateInput26.h"

char endianness;
static unsigned writes;
static int refuse_write(io_func *io, off_t offset, size_t size, void *buffer)
{ (void)io; (void)offset; (void)size; (void)buffer; ++writes; return FALSE; }

static int secure_directory(Volume *volume, const char *path)
{
    HFSPlusCatalogRecord *record = getRecordFromPath2(path, volume, NULL, NULL, FALSE);
    if (!record) return 0;
    int ok = record->recordType == kHFSPlusFolderRecord;
    if (ok) {
        HFSPlusBSDInfo info = ((HFSPlusCatalogFolder *)record)->permissions;
        ok = S_ISDIR(info.fileMode) && info.ownerID == 0 && !(info.fileMode & 0022);
    }
    free(record);
    return ok;
}

int main(int argc, char **argv)
{
    struct stat st;
    if (argc != 2 || lstat(argv[1], &st) || !S_ISREG(st.st_mode)) return 2;
    const unsigned short marker = 1;
    endianness = *(const unsigned char *)&marker ? IS_LITTLE_ENDIAN : IS_BIG_ENDIAN;
    io_func *image = openFlatFileRO(argv[1]);
    if (!image) return 3;
    image->write = refuse_write;
    Volume *volume = openVolume(image);
    int ok = volume && volume->volumeHeader->signature == 0x4858 &&
        volume->volumeHeader->version == 5 && secure_directory(volume, "/") &&
        secure_directory(volume, "/keybags");
    HFSPlusCatalogRecord *record = ok ? getRecordFromPath2(
        "/keybags/.k80-persona-empty-v1", volume, NULL, NULL, FALSE) : NULL;
    if (record) { ok = 0; free(record); }
    record = ok ? getRecordFromPath2("/keybags/persona.kb", volume, NULL, NULL, FALSE) : NULL;
    ok = ok && record && record->recordType == kHFSPlusFileRecord;
    unsigned fileid = 0;
    if (ok) {
        HFSPlusCatalogFile *file = (HFSPlusCatalogFile *)record;
        HFSPlusBSDInfo info = file->permissions;
        ok = S_ISREG(info.fileMode) && (info.fileMode & 07777) == 0600 &&
            info.ownerID == 0 && info.groupID == 0 && file->dataFork.logicalSize == sizeof(zorn26PersonaEmpty);
        fileid = file->fileID;
        if (ok) {
            io_func *data = openRawFile(file->fileID, &file->dataFork, record, volume);
            unsigned char bytes[sizeof(zorn26PersonaEmpty)];
            ok = data && READ(data, 0, sizeof(bytes), bytes) && !memcmp(bytes, zorn26PersonaEmpty, sizeof(bytes));
            if (data) CLOSE(data);
        }
    }
    free(record);
    if (volume) closeVolume(volume);
    CLOSE(image);
    if (!ok || writes) return 4;
    printf("{\"inode\":%u,\"uid\":0,\"gid\":0,\"mode\":384,\"write_attempts\":0}\n", fileid);
    return 0;
}
