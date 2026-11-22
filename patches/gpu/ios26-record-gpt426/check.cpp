#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>

#include LINKED_GPT_HEADER

using IOReturn = int;
constexpr IOReturn kIOReturnSuccess = 0, kIOReturnNotReady = 1, kIOReturnNotPermitted = 2;
constexpr IOReturn kIOReturnExclusiveAccess = 3, kIOReturnIOError = 4;
struct Hp26Record { uint8_t run_id[16]; uint8_t bytes[528]; };
struct ZornLogContextRecord26 { uint8_t bytes[128]; };
constexpr unsigned ZornLogContextOffset26 = 544;
constexpr uint8_t kZornPlatformRecordTrial[16] = {42};
bool hp26_valid(const Hp26Record *record, const uint8_t *id) { return !memcmp(record->run_id, id, 16); }
bool zorn26_log_context_valid(const ZornLogContextRecord26 *, const uint8_t *) { return true; }
bool preemption_enabled() { return true; }
bool ml_at_interrupt_context() { return false; }
bool ml_get_interrupts_enabled() { return true; }
int nativeLock;
bool locked;
void IOLockLock(int *lock) { assert(lock == &nativeLock && !locked); locked = true; }
void IOLockUnlock(int *lock) { assert(lock == &nativeLock && locked); locked = false; }

namespace ZornUfsCore26 {
struct PlatformRecordObservation {
    bool attempted = false;
    unsigned GPTReadsReturned = 0;
    IOReturn GPTReadRaw = kIOReturnNotReady;
    bool GPTPairMatched = false, writerLockObtained = false;
    bool writeReturned = false, readbackReturned = false, readbackMatched = false;
    IOReturn writeRaw = kIOReturnNotReady, readbackRaw = kIOReturnNotReady;
};
constexpr unsigned kDataOffset = 4096;
uint8_t controllerBuffer[kDataOffset + 4096], writtenRecord[4096];
struct {
    bool ready = true, poisoned = false;
    int *lock = &nativeLock;
    uint8_t *virt = controllerBuffer;
    unsigned hc = 1;
} gHost;
bool gLogEnabled, gLogArmed, gRecoveryArmed, gZornDataOpened;
unsigned gZornDataMode, gLogLba, gLogBlocks;
unsigned writes, reads, failRead;
bool failWrite, corruptReadback;
std::array<uint8_t, 6 * 4096> selectedPrimary;
std::array<uint8_t, 5 * 4096> selectedBackup;
constexpr uint32_t logBlock = 49563392;
static_assert(ZornPlatformGpt26::LogLba == logBlock);
bool hostClearUcd() { assert(locked); return true; }

IOReturn readFixture(unsigned lun, uint64_t lba, unsigned count, uint8_t *out)
{
    assert(lun == 0);
    if (++reads == failRead)
        return kIOReturnIOError;
    if (lba == 1 && count == 1)
        memcpy(out, selectedPrimary.data() + 4096, 4096);
    else if (lba == 2 && count == 2)
        memcpy(out, selectedPrimary.data() + 2 * 4096, 8192);
    else if (lba == 64049151 && count == 1)
        memcpy(out, selectedBackup.data() + 4 * 4096, 4096);
    else if (lba == 64049147 && count == 2)
        memcpy(out, selectedBackup.data(), 8192);
    else if (lba == logBlock && count == 1 && writes == 1) {
        memcpy(out, writtenRecord, 4096);
        if (corruptReadback)
            out[512] ^= 1;
    } else
        assert(false);
    return kIOReturnSuccess;
}
IOReturn read4k(unsigned lun, uint64_t lba, unsigned count, uint8_t *out)
{
    assert(!locked);
    return readFixture(lun, lba, count, out);
}
IOReturn read4kLocked(unsigned lun, uint64_t lba, unsigned count, uint8_t *out)
{
    assert(locked);
    return readFixture(lun, lba, count, out);
}
IOReturn hostScsiDir(unsigned lun, const uint8_t *cdb, unsigned size, unsigned direction,
                    unsigned bytes, unsigned timeout, uint32_t *status)
{
    assert(locked && lun == 0 && size == 10 && direction == 1 && bytes == 4096 && timeout == 2000000);
    assert(gLogEnabled && gLogArmed && gLogLba == logBlock && gLogBlocks == 1 && writes == 0);
    const uint8_t expected[10] = {0x2a, 8, uint8_t(logBlock >> 24), uint8_t(logBlock >> 16),
                                  uint8_t(logBlock >> 8), uint8_t(logBlock), 0, 0, 1, 0};
    assert(!memcmp(cdb, expected, size) && reads == 4);
    memcpy(writtenRecord, controllerBuffer + kDataOffset, bytes);
    *status = failWrite ? 1 : 0;
    ++writes;
    return failWrite ? kIOReturnIOError : kIOReturnSuccess;
}

#include LINKED_RECORD_IMPL

template <size_t N>
std::array<uint8_t, N> readWindow(const char *name)
{
    std::ifstream input(name, std::ios::binary);
    std::array<uint8_t, N> data{};
    assert(input.read(reinterpret_cast<char *>(data.data()), N) && input.peek() == EOF);
    return data;
}

void check(Hp26Record &record, unsigned callCount, unsigned expectedWrites, IOReturn expected)
{
    platformRecordAttempted = 0;
    writes = reads = 0;
    PlatformRecordObservation result{};
    assert(persistPlatformRecordOnce(record, result) == expected);
    assert(reads == callCount && writes == expectedWrites && result.GPTReadsReturned == (reads == 5 ? 4u : reads));
    assert(result.GPTPairMatched == (expectedWrites == 1));
    assert(!locked && !gLogEnabled && !gLogArmed && !gRecoveryArmed && !gLogLba && !gLogBlocks);
    if (writes) {
        assert(!memcmp(writtenRecord, &record, sizeof(record)));
        for (size_t i = sizeof(record); i < sizeof(writtenRecord); ++i)
            assert(!writtenRecord[i]);
    }
    PlatformRecordObservation second{};
    assert(persistPlatformRecordOnce(record, second) == kIOReturnExclusiveAccess);
    assert(reads == callCount && writes == expectedWrites && !second.attempted);
}
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    using namespace ZornUfsCore26;
    const auto referencePrimary = readWindow<6 * 4096>(argv[1]);
    const auto referenceBackup = readWindow<5 * 4096>(argv[2]);
    const auto observedPrimary = readWindow<6 * 4096>(argv[3]);
    const auto observedBackup = readWindow<5 * 4096>(argv[4]);
    const auto &acceptedPrimary = POST_FLASH ? observedPrimary : referencePrimary;
    const auto &acceptedBackup = POST_FLASH ? observedBackup : referenceBackup;
    const auto &refusedPrimary = POST_FLASH ? referencePrimary : observedPrimary;
    const auto &refusedBackup = POST_FLASH ? referenceBackup : observedBackup;
    Hp26Record record{};
    memcpy(record.run_id, kZornPlatformRecordTrial, 16);
    memset(record.bytes, 0xab, sizeof(record.bytes));

    selectedPrimary = refusedPrimary;
    selectedBackup = refusedBackup;
    check(record, 2, 0, kIOReturnNotPermitted);
    selectedBackup = acceptedBackup;
    check(record, 2, 0, kIOReturnNotPermitted);
    selectedPrimary = acceptedPrimary;
    selectedBackup = refusedBackup;
    check(record, 4, 0, kIOReturnNotPermitted);
    selectedBackup = acceptedBackup;
    check(record, 5, 1, kIOReturnSuccess);
    selectedPrimary[2 * 4096 + 48] ^= 1;
    check(record, 2, 0, kIOReturnNotPermitted);
    selectedPrimary = acceptedPrimary;
    selectedBackup[48] ^= 1;
    check(record, 4, 0, kIOReturnNotPermitted);
    selectedBackup = acceptedBackup;
    failRead = 3;
    check(record, 3, 0, kIOReturnIOError);
    failRead = 0;
    failWrite = true;
    check(record, 4, 1, kIOReturnIOError);
    failWrite = false;
    corruptReadback = true;
    check(record, 5, 1, kIOReturnIOError);
    std::puts(POST_FLASH ? "PASS post-flash exact GPT pair and native one-page writer gates"
                         : "PASS original v424 rejects the observed post-flash GPT before any log write");
}
