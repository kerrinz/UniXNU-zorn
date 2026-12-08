// SPDX-License-Identifier: BSD-2-Clause-Patent
// Strictly read-only LUN 4 ("modem_a") reader compiled inside ZornUfsCore26.
// Only SCSI TEST UNIT READY and READ(10) on LUN 4 are permitted while a
// modem read is active; no write or non-LUN-4 command is ever admitted.

namespace {

struct ModemPartition {
    uint64_t first;
    uint64_t blocks;
};

ModemPartition gModemPartition = {};
unsigned gModemStage = 0;
uint32_t gModemResult = 0;
uint32_t gModemSense = 0;
bool gModemReadActive = false;

bool modemReadCommandAllowed(const uint8_t *u, uint32_t dir, uint32_t bytes)
{
    if (!gModemReadActive || !u) return false;
    if (u[0] != 1u || u[2] != 4u || u[3] || u[8] || u[10] || u[11]) return false;
    const uint32_t transfer = (uint32_t(u[12]) << 24) | (uint32_t(u[13]) << 16) |
                              (uint32_t(u[14]) << 8) | u[15];
    if (transfer != bytes) return false;
    const uint8_t *c = u + 16;
    if (dir == 0u && bytes == 0u && u[1] == 0u && c[0] == 0u) {
        for (unsigned i = 1; i < 16; ++i) {
            if (c[i]) return false;
        }
        return true;
    }
    if (dir == 2u && bytes > 0u && bytes <= 131072u && (bytes & 4095u) == 0u &&
        u[1] == 0x40u && c[0] == 0x28u) {
        if (c[1] || c[6] || c[9]) return false;
        for (unsigned i = 10; i < 16; ++i) {
            if (c[i]) return false;
        }
        const uint32_t count = (uint32_t(c[7]) << 8) | c[8];
        return count >= 1u && count <= 32u && bytes == count * 4096u;
    }
    return false;
}

uint32_t modemLe32(const uint8_t *p)
{
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
           (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

uint64_t modemLe64(const uint8_t *p)
{
    return uint64_t(modemLe32(p)) | (uint64_t(modemLe32(p + 4)) << 32);
}

uint32_t modemCrc32(const uint8_t *p, size_t n, bool header)
{
    uint32_t c = ~0u;
    for (size_t i = 0; i < n; ++i) {
        c ^= (header && i >= 16 && i < 20) ? 0u : p[i];
        for (unsigned b = 0; b < 8; ++b) {
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
        }
    }
    return ~c;
}

uint32_t modemGptBytes(const uint8_t *h, size_t bytes)
{
    static const uint8_t magic[8] = {'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T'};
    if (!h || bytes != 4096u) return 0;
    for (unsigned i = 0; i < 8; ++i) {
        if (h[i] != magic[i]) return 0;
    }
    const uint32_t count = modemLe32(h + 80);
    const uint32_t size = modemLe32(h + 12);
    if (modemLe32(h + 8) != 0x10000u || size != 92u || modemLe32(h + 20) ||
        modemLe64(h + 24) != 1ULL || modemLe64(h + 72) != 2ULL ||
        !count || count > 128u || modemLe32(h + 84) != 128u ||
        modemCrc32(h, size, true) != modemLe32(h + 16)) {
        return 0;
    }
    const uint64_t first = modemLe64(h + 40);
    const uint64_t last = modemLe64(h + 48);
    const uint64_t backup = modemLe64(h + 32);
    const uint64_t arrayBlocks = (uint64_t(count) * 128ULL + 4095ULL) / 4096ULL;
    if (first < 2ULL + arrayBlocks || first > last || backup > 0xffffffffULL ||
        last >= backup || backup - last <= arrayBlocks) {
        return 0;
    }
    return count * 128u;
}

bool modemGptFind(const uint8_t *h, const uint8_t *entries, size_t bytes, ModemPartition *out)
{
    const uint32_t need = modemGptBytes(h, 4096u);
    if (!need || !entries || !out || bytes != need ||
        modemCrc32(entries, bytes, false) != modemLe32(h + 88)) {
        return false;
    }
    static const char name[] = "modem_a";
    ModemPartition found = {};
    uint32_t selected = 0;
    const uint64_t usableFirst = modemLe64(h + 40);
    const uint64_t usableLast = modemLe64(h + 48);
    for (uint32_t i = 0; i < need / 128u; ++i) {
        const uint8_t *e = entries + i * 128u;
        unsigned used = 0;
        for (unsigned b = 0; b < 16; ++b) used |= e[b];
        if (!used) continue;
        bool match = true;
        for (unsigned c = 0; c < 36; ++c) {
            const uint8_t expected = (c < sizeof(name) - 1) ? static_cast<uint8_t>(name[c]) : 0u;
            if (e[56 + c * 2] != expected || e[57 + c * 2] != 0u) {
                match = false;
                break;
            }
        }
        if (!match) continue;
        const uint64_t first = modemLe64(e + 32);
        const uint64_t last = modemLe64(e + 40);
        if (found.blocks || first > last || first < usableFirst || last > usableLast) {
            return false;
        }
        found.first = first;
        found.blocks = last - first + 1ULL;
        selected = i;
    }
    if (!found.blocks) return false;
    for (uint32_t i = 0; i < need / 128u; ++i) {
        const uint8_t *e = entries + i * 128u;
        unsigned used = 0;
        for (unsigned b = 0; b < 16; ++b) used |= e[b];
        if (!used) continue;
        const uint64_t first = modemLe64(e + 32);
        const uint64_t last = modemLe64(e + 40);
        if (first > last || first < usableFirst || last > usableLast) return false;
        if (i == selected) continue;
        if (first < found.first + found.blocks && found.first <= last) return false;
    }
    *out = found;
    return true;
}

IOReturn modemScsi(uint64_t lba, uint32_t blocks, void *to)
{
    if (blocks > 32u || lba > 0xffffffffULL || (blocks && (!to || lba > 0xffffffffULL - (blocks - 1u)))) {
        return kIOReturnBadArgument;
    }
    if (!gHost.ready || gHost.poisoned || !gHost.lock) return kIOReturnNotReady;
    uint8_t cdb[10] = {};
    if (blocks) {
        cdb[0] = 0x28u;
        cdb[2] = static_cast<uint8_t>(lba >> 24);
        cdb[3] = static_cast<uint8_t>(lba >> 16);
        cdb[4] = static_cast<uint8_t>(lba >> 8);
        cdb[5] = static_cast<uint8_t>(lba);
        cdb[7] = static_cast<uint8_t>(blocks >> 8);
        cdb[8] = static_cast<uint8_t>(blocks);
    }
    uint32_t scsi = 0;
    IOLockLock(gHost.lock);
    IOReturn status = kIOReturnNotReady;
    if (gHost.ready && !gHost.poisoned) {
        gModemReadActive = true;
        status = hostScsiDir(4u, cdb, blocks ? 10u : 6u, blocks ? 2u : 0u,
                             blocks * 4096u, 1000000u, &scsi);
        gModemReadActive = false;
        if (status == kIOReturnSuccess && blocks) {
            memcpy(to, gHost.virt + kDataOffset, blocks * 4096u);
        }
    }
    gModemResult = static_cast<uint32_t>(status);
    gModemSense = gRootDiagnostic.sense;
    IOLockUnlock(gHost.lock);
    return status;
}

}  // namespace

extern "C" void zorn_modem_status(unsigned *stage, uint32_t *result, uint32_t *sense)
{
    if (stage) *stage = gModemStage;
    if (result) *result = gModemResult;
    if (sense) *sense = gModemSense;
}

extern "C" int zorn_modem_partition(uint64_t *blocks)
{
    gModemStage = 1u;
    if (!blocks || !gHost.ready || gHost.poisoned || !gHost.lock) return 0;
    if (gModemPartition.blocks) {
        *blocks = gModemPartition.blocks;
        gModemStage = 8u;
        return 1;
    }
    bool ready = false;
    gModemStage = 2u;
    for (unsigned i = 0; i < 3u && !ready; ++i) {
        ready = modemScsi(0, 0, nullptr) == kIOReturnSuccess;
        if (gHost.poisoned) return 0;
        if (!ready) IOSleep(20);
    }
    if (!ready) return 0;
    static uint8_t header[4096], entries[16384], again[4096];
    gModemStage = 3u;
    if (modemScsi(1, 1, header) != kIOReturnSuccess) return 0;
    gModemStage = 4u;
    const uint32_t bytes = modemGptBytes(header, sizeof(header));
    if (!bytes) return 0;
    gModemStage = 5u;
    if (modemScsi(2, (bytes + 4095u) / 4096u, entries) != kIOReturnSuccess) return 0;
    gModemStage = 6u;
    ModemPartition part = {};
    if (!modemGptFind(header, entries, bytes, &part)) return 0;
    gModemStage = 7u;
    if (modemScsi(1, 1, again) != kIOReturnSuccess || memcmp(header, again, sizeof(header)) != 0) {
        return 0;
    }
    gModemPartition = part;
    *blocks = part.blocks;
    gModemStage = 8u;
    return 1;
}

extern "C" int zorn_modem_read(uint64_t lba, uint32_t blocks, void *to)
{
    if (!gModemPartition.blocks || !to || !blocks || blocks > 32u ||
        lba >= gModemPartition.blocks || blocks > gModemPartition.blocks - lba) {
        return 0;
    }
    return modemScsi(gModemPartition.first + lba, blocks, to) == kIOReturnSuccess;
}
