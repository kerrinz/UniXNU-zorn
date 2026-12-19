// SPDX-License-Identifier: BSD-2-Clause-Patent
// Emit the initial 4 KiB K80 Data header with the official RamBlock codec.
#include "PersistOverlay.h"
#include <cstdio>

static int hexValue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

int main(int argc, const char *argv[])
{
    if ((argc != 2 && argc != 3) || strlen(argv[1]) != 64 ||
        (argc == 3 && (strlen(argv[2]) != 1 || argv[2][0] < '1' || argv[2][0] > '4')))
        return 2;
    uint8_t seed[32];
    for (size_t i = 0; i < sizeof(seed); ++i) {
        int high = hexValue(argv[1][2 * i]);
        int low = hexValue(argv[1][2 * i + 1]);
        if (high < 0 || low < 0)
            return 2;
        seed[i] = uint8_t((high << 4) | low);
    }
    const uint64_t pages = (uint64_t(argc == 3 ? argv[2][0] - '0' : 4) << 30) / persist::kBlock;
    static_assert(persist::kBlock == 4096);
    uint8_t header[persist::kBlock];
    persist::encodeHeader(header, pages, seed, 1);
    uint64_t generation = 0;
    if (persist::checkHeader(header, pages, seed, &generation) || generation != 1)
        return 3;
    return std::fwrite(header, 1, sizeof(header), stdout) == sizeof(header) &&
           std::fflush(stdout) == 0 ? 0 : 4;
}
