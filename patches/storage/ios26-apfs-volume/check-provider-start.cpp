// Exercise the board's pre-PID1 ordering without starting I/O or loading a host kext.
#include <cassert>
#include <cstdio>
#include <cstring>

using OSReturn = int;
constexpr OSReturn kOSReturnSuccess = 0;
constexpr int kOSKextExcludeNone = 0;
static OSReturn module_result;
static unsigned media_result, module_calls, media_calls;

struct OSKext {
    static OSReturn loadKextWithIdentifier(const char *name, bool defer, bool delay_unload,
                                           int exclude_start, int exclude_matching)
    {
        assert(std::strcmp(name, "com.apple.filesystems.apfs") == 0);
        assert(!defer && !delay_unload && !exclude_start && !exclude_matching);
        assert(media_calls == 0);
        ++module_calls;
        return module_result;
    }
};

static unsigned zorn26_install_retained_personalities()
{
    assert(module_calls == 1 && module_result == kOSReturnSuccess);
    ++media_calls;
    return media_result;
}

#define IOLog std::printf
#include "../ios26-unixnu-ramblock/ZornApfsDataStart26.inc"

int main()
{
    module_result = -1;
    assert(zorn26_start_apfs_data_media() == 5 && module_calls == 1 && !media_calls);
    module_result = kOSReturnSuccess;
    for (media_result = 2; media_result <= 4; ++media_result) {
        module_calls = media_calls = 0;
        assert(zorn26_start_apfs_data_media() == media_result && media_calls == 1);
    }
    std::puts("PASS APFS start failure, matching order and media-publication results");
}
