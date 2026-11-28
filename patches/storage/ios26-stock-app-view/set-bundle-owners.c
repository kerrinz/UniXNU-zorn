/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "common.h"
#include "abstractfile.h"
#include "hfs/hfslib.h"
#include <arpa/inet.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

char endianness;

static const char native_session_profile[] =
    "/System/Library/Preferences/Logging/Subsystems/com.apple.usermanagerd.plist";

static int set_owner(Volume *volume, const char *path)
{
    HFSPlusCatalogKey key;
    HFSPlusCatalogRecord *record = getRecordFromPath2(path, volume, NULL, &key, FALSE);
    if (!record)
        return 0;
    const int type = record->recordType;
    free(record);
    if (type != kHFSPlusFolderRecord && type != kHFSPlusFileRecord)
        return 0;

    BTree *tree = volume->catalogTree;
    uint32_t node;
    int exact, index;
    record = search(tree, (BTKey *)&key, &exact, &node, &index);
    if (!record || !exact || record->recordType != type) {
        free(record);
        return 0;
    }
    HFSPlusBSDInfo info;
    size_t offset;
    if (type == kHFSPlusFolderRecord) {
        info = ((HFSPlusCatalogFolder *)record)->permissions;
        offset = offsetof(HFSPlusCatalogFolder, permissions);
    } else {
        info = ((HFSPlusCatalogFile *)record)->permissions;
        offset = offsetof(HFSPlusCatalogFile, permissions);
    }
    free(record);
    const off_t position = getRecordOffset(index, node, tree) + sizeof(key.keyLength) + key.keyLength + offset;
    uint32_t before[2];
    uint32_t after[] = {htonl(0), htonl(strcmp(path, native_session_profile) ? 80 : 0)};
    /* Catalog records have fixed-size permission fields. Keep the B-tree layout. */
    return READ(tree->io, position, sizeof(before), before) &&
           ntohl(before[0]) == info.ownerID && ntohl(before[1]) == info.groupID &&
           WRITE(tree->io, position, sizeof(after), after);
}

int main(int argc, char **argv)
{
    struct stat st;
    if (argc != 2 || lstat(argv[1], &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_nlink != 1 || (st.st_mode & 0777) != 0600)
        return 2;
    const unsigned short marker = 1;
    endianness = *(const unsigned char *)&marker ? IS_LITTLE_ENDIAN : IS_BIG_ENDIAN;
    io_func *image = openFlatFile(argv[1]);
    if (!image)
        return 3;
    Volume *volume = openVolume(image);
    int ok = volume && volume->volumeHeader->signature == 0x4858 &&
             volume->volumeHeader->version == 5 && (volume->volumeHeader->attributes & (1u << 8));
    char path[4096];
    unsigned count = 0;
    while (ok && fgets(path, sizeof(path), stdin)) {
        char *newline = strchr(path, '\n');
        if (newline)
            *newline = '\0';
        static const char *const bundles[] = {"/Applications/Calculator.app", "/Applications/Weather.app"};
        int allowed = !strcmp(path, native_session_profile);
        for (size_t i = 0; i < sizeof(bundles) / sizeof(bundles[0]); ++i) {
            const size_t length = strlen(bundles[i]);
            if (!strncmp(path, bundles[i], length) && (!path[length] || path[length] == '/'))
                allowed = 1;
        }
        ok = newline && allowed && !strstr(path, "/../") && !strstr(path, "/./") &&
             !strstr(path, "//") && strcmp(path + strlen(path) - 3, "/..") &&
             set_owner(volume, path);
        count += ok;
    }
    if (volume)
        closeVolume(volume);
    CLOSE(image);
    return ok && count && !ferror(stdin) ? 0 : 4;
}
